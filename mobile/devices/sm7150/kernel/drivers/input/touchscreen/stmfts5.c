// SPDX-License-Identifier: GPL-2.0
/* STMicroelectronics FTS5 Touchscreen device driver
 *
 * The FTS5 (FTM5) half of the stmfts driver, as a driver of its own: the
 * kernel's stmfts.c drives the older FTS4 controllers under "st,stmfts",
 * and this one binds "st,stmfts5" with the same power, reset and runtime
 * PM handling and the FTS5 event and command set.
 *
 * Copyright 2017 Samsung Electronics Co., Ltd.
 * Copyright 2017 Andi Shyti <andi@etezian.org>
 * Copyright David Heidelberg <david@ixit.cz>
 * Copyright Petr Hodina <petr.hodina@protonmail.com>
 */

#include <linux/bits.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/input/mt.h>
#include <linux/input/touchscreen.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>

/* I2C commands */
#define STMFTS_READ_ALL_EVENT			0x86
#define STMFTS_SLEEP_IN				0x90
#define STMFTS_SLEEP_OUT			0x91
#define STMFTS_FULL_FORCE_CALIBRATION		0xa2
#define STMFTS_MS_CX_TUNING			0xa3
#define STMFTS_SS_CX_TUNING			0xa4
#define STMFTS5_SET_SCAN_MODE			0xa0

/* FTS5 scan mode commands */
#define STMFTS5_SCAN_MODE_ACTIVE		0x00
#define STMFTS5_SCAN_ACTIVE_MULTI_TOUCH		BIT(0)

/* events */
#define STMFTS_EV_NO_EVENT			0x00

/*
 * FTS5 events: the event ID is in the high nibble of event[0], the low
 * nibble carries additional payload (bits 5:4 of the touch major axis for
 * touch events), so it must be masked before comparing.
 */
#define STMFTS5_EV_CONTROLLER_READY		0x03
#define STMFTS5_EV_MULTI_TOUCH_ENTER		0x10
#define STMFTS5_EV_MULTI_TOUCH_MOTION		0x20
#define STMFTS5_EV_MULTI_TOUCH_LEAVE		0x30
#define STMFTS5_EV_STATUS_UPDATE		0x40
#define STMFTS5_EV_USER_REPORT			0x50
#define STMFTS5_EV_DEBUG			0xe0
#define STMFTS5_EV_ERROR			0xf0

/* multi touch related event masks */
#define STMFTS_MASK_TOUCH_ID			0xf0
#define STMFTS_MASK_X_MSB			0x0f
#define STMFTS_MASK_Y_LSB			0xf0
#define STMFTS5_MASK_EVENT_ID			0xf0
#define STMFTS5_MASK_TOUCH_TYPE			0x0f
#define STMFTS5_MASK_MAJOR_MSB			0x0c
#define STMFTS5_MASK_MINOR_MSB			0xc0

/* touch type classifications */
#define STMFTS_TOUCH_TYPE_INVALID		0x00
#define STMFTS_TOUCH_TYPE_FINGER		0x01
#define STMFTS_TOUCH_TYPE_GLOVE			0x02
#define STMFTS_TOUCH_TYPE_STYLUS		0x03
#define STMFTS_TOUCH_TYPE_PALM			0x04
#define STMFTS_TOUCH_TYPE_HOVER			0x05

/*
 * FTM5 firmware boots after reset (CRC over its flash sections) and posts
 * CONTROLLER_READY only when done: a few hundred ms on the Pixel 4a FTM5.
 */
#define STMFTS_RESET_TIMEOUT_MS	500
/* How long the event FIFO is polled when no interrupt brought the ready event. */
#define STMFTS_READY_POLL_MS	1500

#define STMFTS_EVENT_SIZE	8
#define STMFTS_STACK_DEPTH	32
#define STMFTS_DATA_MAX_SIZE	(STMFTS_EVENT_SIZE * STMFTS_STACK_DEPTH)
#define STMFTS_MAX_FINGERS	10
#define STMFTS_DEV_NAME		"stmfts5"

static const struct regulator_bulk_data stmfts_supplies[] = {
	{ .supply = "vdd" },
	{ .supply = "avdd" },
};

struct stmfts_data {
	struct i2c_client *client;
	struct input_dev *input;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *mode_switch_gpio;
	struct mutex mutex;

	struct touchscreen_properties prop;

	struct regulator_bulk_data *supplies;

	u8 data[STMFTS_DATA_MAX_SIZE];

	struct completion cmd_done;
};

/*
 * The FIFO is read as ST's own FTM5 driver reads it: one event, whose byte 7
 * (bits 4:0) says how many more wait, then exactly those. Nothing is read past
 * the FIFO's end, and a 100 kHz bus moves 8 bytes an event instead of 256 a
 * pass. Returns how many events are in sdata->data, or an error.
 */
static int stmfts_xfer(struct stmfts_data *sdata, u8 *buf, u16 len)
{
	u8 cmd = STMFTS_READ_ALL_EVENT;
	struct i2c_msg msgs[2] = {
		{ .addr = sdata->client->addr, .len = 1, .buf = &cmd },
		{ .addr = sdata->client->addr, .flags = I2C_M_RD, .len = len, .buf = buf },
	};
	int ret = i2c_transfer(sdata->client->adapter, msgs, ARRAY_SIZE(msgs));

	if (ret < 0)
		return ret;
	return ret == ARRAY_SIZE(msgs) ? 0 : -EIO;
}

static int stmfts_read_events(struct stmfts_data *sdata)
{
	int err, more;

	err = stmfts_xfer(sdata, sdata->data, STMFTS_EVENT_SIZE);
	if (err)
		return err;
	if (sdata->data[0] == STMFTS_EV_NO_EVENT)
		return 0;
	more = min_t(int, sdata->data[7] & 0x1f, STMFTS_STACK_DEPTH - 1);
	if (more) {
		err = stmfts_xfer(sdata, sdata->data + STMFTS_EVENT_SIZE,
				  more * STMFTS_EVENT_SIZE);
		if (err)
			more = 0;	/* the first is still good */
	}
	return 1 + more;
}

static void stmfts5_report_contact_event(struct stmfts_data *sdata,
					 const u8 event[])
{
	/*
	 * FTS5 touch event format:
	 * event[0] = event ID (high nibble) | major bits 5:4 (bits 3:2)
	 * event[1] = touch ID (high nibble) | touch type (low nibble)
	 * event[2] = X bits 7:0
	 * event[3] = Y bits 3:0 (high nibble) | X bits 11:8 (low nibble)
	 * event[4] = Y bits 11:4
	 * event[5] = pressure
	 * event[6] = major bits 3:0 (high nibble) | minor bits 3:0 (low nibble)
	 * event[7] = minor bits 5:4 (bits 7:6)
	 */
	u8 touch_id = (event[1] & STMFTS_MASK_TOUCH_ID) >> 4;
	u8 touch_type = event[1] & STMFTS5_MASK_TOUCH_TYPE;
	u16 x = ((event[3] & STMFTS_MASK_X_MSB) << 8) | event[2];
	u16 y = (event[4] << 4) | ((event[3] & STMFTS_MASK_Y_LSB) >> 4);
	u8 area = event[5];
	u8 maj = ((event[0] & STMFTS5_MASK_MAJOR_MSB) << 2) | (event[6] >> 4);
	u8 min = ((event[7] & STMFTS5_MASK_MINOR_MSB) >> 2) | (event[6] & 0x0f);
	/* Distance is 0 for touching, max for hovering */
	int distance = 0;
	unsigned int tool;

	if (touch_id >= STMFTS_MAX_FINGERS) {
		dev_warn(&sdata->client->dev,
			 "invalid slot ID %u\n", touch_id);
		return;
	}

	switch (touch_type) {
	case STMFTS_TOUCH_TYPE_STYLUS:
		tool = MT_TOOL_PEN;
		break;

	case STMFTS_TOUCH_TYPE_FINGER:
	case STMFTS_TOUCH_TYPE_GLOVE:
		tool = MT_TOOL_FINGER;
		break;

	case STMFTS_TOUCH_TYPE_PALM:
		/* Palm touch - report but can be filtered by userspace */
		tool = MT_TOOL_PALM;
		break;

	case STMFTS_TOUCH_TYPE_HOVER:
		tool = MT_TOOL_FINGER;
		distance = 255;
		break;

	case STMFTS_TOUCH_TYPE_INVALID:
	default:
		dev_warn(&sdata->client->dev,
			 "invalid touch type %d for slot %d\n",
			 touch_type, touch_id);
		return;
	}

	if (touch_type == STMFTS_TOUCH_TYPE_HOVER) {
		area = 0;
	} else if (!area) {
		/*
		 * Should not happen for contact events. Set minimum pressure
		 * to prevent touch from being dropped.
		 */
		dev_warn_once(&sdata->client->dev,
			      "zero pressure on contact event, slot %d\n",
			      touch_id);
		area = 1;
	}

	input_mt_slot(sdata->input, touch_id);
	input_mt_report_slot_state(sdata->input, tool, true);

	touchscreen_report_pos(sdata->input, &sdata->prop, x, y, true);
	input_report_abs(sdata->input, ABS_MT_TOUCH_MAJOR, maj);
	input_report_abs(sdata->input, ABS_MT_TOUCH_MINOR, min);
	input_report_abs(sdata->input, ABS_MT_PRESSURE, area);
	input_report_abs(sdata->input, ABS_MT_DISTANCE, distance);
}

static void stmfts5_report_contact_release(struct stmfts_data *sdata,
					   const u8 event[])
{
	/* format: touch ID is in high 4 bits of event[1] */
	u8 touch_id = (event[1] & STMFTS_MASK_TOUCH_ID) >> 4;

	if (touch_id >= STMFTS_MAX_FINGERS) {
		dev_warn(&sdata->client->dev,
			 "invalid slot ID %u\n", touch_id);
		return;
	}

	input_mt_slot(sdata->input, touch_id);
	input_mt_report_slot_inactive(sdata->input);
}

static void stmfts5_parse_events(struct stmfts_data *sdata, int count)
{
	for (int i = 0; i < count; i++) {
		u8 *event = &sdata->data[i * STMFTS_EVENT_SIZE];

		dev_dbg(&sdata->client->dev, "event %d/%d %*ph\n", i, count,
			STMFTS_EVENT_SIZE, event);

		switch (event[0]) {
		case STMFTS_EV_NO_EVENT:
			goto sync;

		case STMFTS5_EV_CONTROLLER_READY:
			complete(&sdata->cmd_done);
			continue;
		}

		switch (event[0] & STMFTS5_MASK_EVENT_ID) {
		case STMFTS5_EV_STATUS_UPDATE:
		case STMFTS5_EV_USER_REPORT:
		case STMFTS5_EV_DEBUG:
			continue;

		case STMFTS5_EV_MULTI_TOUCH_ENTER:
		case STMFTS5_EV_MULTI_TOUCH_MOTION:
			stmfts5_report_contact_event(sdata, event);
			break;

		case STMFTS5_EV_MULTI_TOUCH_LEAVE:
			stmfts5_report_contact_release(sdata, event);
			break;

		case STMFTS5_EV_ERROR:
			dev_warn(&sdata->client->dev,
				 "error code: 0x%x%x%x%x%x%x",
				 event[6], event[5], event[4],
				 event[3], event[2], event[1]);
			break;

		default:
			dev_err(&sdata->client->dev,
				"unknown FTS5 event %#02x\n", event[0]);
		}
	}

sync:
	input_mt_sync_frame(sdata->input);
	input_sync(sdata->input);
}

static irqreturn_t stmfts_irq_handler(int irq, void *dev)
{
	struct stmfts_data *sdata = dev;
	int err;

	guard(mutex)(&sdata->mutex);

	err = stmfts_read_events(sdata);
	if (unlikely(err < 0))
		dev_err_ratelimited(&sdata->client->dev,
				    "failed to read events: %d\n", err);
	else
		stmfts5_parse_events(sdata, err);

	return IRQ_HANDLED;
}

static int stmfts5_set_scan(struct stmfts_data *sdata, bool enable)
{
	u8 scan_mode_cmd[3] = { STMFTS5_SET_SCAN_MODE, STMFTS5_SCAN_MODE_ACTIVE,
				enable ? STMFTS5_SCAN_ACTIVE_MULTI_TOUCH : 0 };
	int err;

	err = i2c_master_send(sdata->client, scan_mode_cmd,
			      sizeof(scan_mode_cmd));
	if (err != sizeof(scan_mode_cmd))
		return err < 0 ? err : -EIO;

	return 0;
}

static int stmfts_input_open(struct input_dev *dev)
{
	struct stmfts_data *sdata = input_get_drvdata(dev);
	int err;

	err = pm_runtime_resume_and_get(&sdata->client->dev);
	if (err)
		return err;

	err = stmfts5_set_scan(sdata, true);
	if (err)
		pm_runtime_put_sync(&sdata->client->dev);

	return err;
}

static void stmfts_input_close(struct input_dev *dev)
{
	struct stmfts_data *sdata = input_get_drvdata(dev);
	int err;

	err = stmfts5_set_scan(sdata, false);
	if (err)
		dev_warn(&sdata->client->dev,
			 "failed to disable touchscreen: %d\n", err);

	pm_runtime_put_sync(&sdata->client->dev);
}

static int stmfts5_configure(struct stmfts_data *sdata)
{
	u8 event[STMFTS_EVENT_SIZE];
	int err;

	/* Verify I2C communication */
	err = i2c_smbus_read_i2c_block_data(sdata->client,
					    STMFTS_READ_ALL_EVENT,
					    sizeof(event), event);
	if (err < 0)
		return err;

	return 0;
}

/*
 * No interrupt brought CONTROLLER_READY: the event FIFO is read over I2C
 * until it shows the event or the poll ends. An I2C error is kept, so a
 * controller that does not answer at all (absent, or unpowered) is told
 * apart from one that answers but never becomes ready; the last event
 * read is given back for the log.
 */
static int stmfts5_poll_ready(struct stmfts_data *sdata, u8 *event)
{
	unsigned long end = jiffies + msecs_to_jiffies(STMFTS_READY_POLL_MS);
	int err = -ETIMEDOUT, ret;

	do {
		if (completion_done(&sdata->cmd_done))
			return 0;
		ret = i2c_smbus_read_i2c_block_data(sdata->client,
						    STMFTS_READ_ALL_EVENT,
						    STMFTS_EVENT_SIZE, event);
		if (ret < 0) {
			err = ret;
		} else {
			err = -ETIMEDOUT;
			if (event[0] == STMFTS5_EV_CONTROLLER_READY)
				return 0;
		}
		msleep(20);
	} while (time_before(jiffies, end));

	return completion_done(&sdata->cmd_done) ? 0 : err;
}

/*
 * The FTM5 system reset its own firmware library makes: 0x80 written to
 * the hardware register 0x20000024 (FTS_CMD_HW_REG_W, a 32-bit address).
 * Some boards post CONTROLLER_READY after this and not after the reset line.
 */
static int stmfts5_system_reset(struct stmfts_data *sdata)
{
	static const u8 cmd[] = { 0xfa, 0x20, 0x00, 0x00, 0x24, 0x80 };
	int ret = i2c_master_send(sdata->client, cmd, sizeof(cmd));

	return ret < 0 ? ret : ret == sizeof(cmd) ? 0 : -EIO;
}

static int stmfts_power_on(struct stmfts_data *sdata)
{
	int err;

	if (sdata->reset_gpio) {
		gpiod_set_value_cansleep(sdata->reset_gpio, 1);
		/* a short delay before powering up */
		usleep_range(1000, 1500);
	}

	err = regulator_bulk_enable(ARRAY_SIZE(stmfts_supplies),
				    sdata->supplies);
	if (err)
		return err;

	if (sdata->reset_gpio) {
		reinit_completion(&sdata->cmd_done);

		/*
		 * The datasheet does not specify the power on time, but
		 * considering that the reset time is < 10ms, sleep for 20ms
		 * to be sure before releasing reset line.
		 */
		msleep(20);
		gpiod_set_value_cansleep(sdata->reset_gpio, 0);

		enable_irq(sdata->client->irq);

		if (!wait_for_completion_timeout(&sdata->cmd_done,
						 msecs_to_jiffies(STMFTS_RESET_TIMEOUT_MS))) {
			u8 event[STMFTS_EVENT_SIZE] = { 0 };

			err = stmfts5_poll_ready(sdata, event);
			if (err == -ETIMEDOUT) {
				reinit_completion(&sdata->cmd_done);
				err = stmfts5_system_reset(sdata);
				if (!err)
					err = stmfts5_poll_ready(sdata, event);
			}
			if (err == -ETIMEDOUT) {
				/*
				 * It answers on I2C but posted no ready event,
				 * after the line and after its own reset: it is
				 * taken as up, and its touch events tell.
				 */
				dev_warn(&sdata->client->dev,
					 "no ready event after reset, going on; last event %*ph\n",
					 STMFTS_EVENT_SIZE, event);
				err = 0;
			} else if (err) {
				dev_err(&sdata->client->dev,
					"controller not ready after reset: it does not answer on I2C (%d)\n",
					err);
				goto err_disable_irq;
			}
		}
	} else {
		/*
		 * We do not know the real controller state (was it powered
		 * off or reset). Let's hope that this is enough time to
		 * initialize.
		 */
		msleep(70);

		enable_irq(sdata->client->irq);
	}

	err = stmfts5_configure(sdata);
	if (err)
		goto err_disable_irq;

	/*
	 * At this point no one is using the touchscreen
	 * and I don't really care about the return value
	 */
	(void)i2c_smbus_write_byte(sdata->client, STMFTS_SLEEP_IN);

	return 0;

err_disable_irq:
	disable_irq(sdata->client->irq);

	if (sdata->reset_gpio)
		gpiod_set_value_cansleep(sdata->reset_gpio, 1);

	regulator_bulk_disable(ARRAY_SIZE(stmfts_supplies), sdata->supplies);
	return err;
}

static void stmfts_power_off(void *data)
{
	struct stmfts_data *sdata = data;

	disable_irq(sdata->client->irq);

	if (sdata->reset_gpio)
		gpiod_set_value_cansleep(sdata->reset_gpio, 1);

	regulator_bulk_disable(ARRAY_SIZE(stmfts_supplies), sdata->supplies);
}

static int stmfts5_setup_input(struct stmfts_data *sdata)
{
	struct device *dev = &sdata->client->dev;

	sdata->mode_switch_gpio = devm_gpiod_get_optional(dev, "mode-switch",
							  GPIOD_OUT_HIGH);
	if (IS_ERR(sdata->mode_switch_gpio))
		return dev_err_probe(dev, PTR_ERR(sdata->mode_switch_gpio),
				     "Failed to get GPIO 'switch'\n");

	/* Set resolution for accurate calibration */
	if (!input_abs_get_res(sdata->input, ABS_MT_POSITION_X))
		input_abs_set_res(sdata->input, ABS_MT_POSITION_X, 10);
	if (!input_abs_get_res(sdata->input, ABS_MT_POSITION_Y))
		input_abs_set_res(sdata->input, ABS_MT_POSITION_Y, 10);

	input_set_abs_params(sdata->input, ABS_MT_DISTANCE, 0, 255, 0, 0);
	input_set_abs_params(sdata->input, ABS_MT_TOOL_TYPE, 0,
			     MT_TOOL_PALM, 0, 0);

	/* The panel is the touch surface: contacts sit on the screen. */
	__set_bit(INPUT_PROP_DIRECT, sdata->input->propbit);

	return input_mt_init_slots(sdata->input, STMFTS_MAX_FINGERS,
				   INPUT_MT_DIRECT);
}

static int stmfts_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	int err;
	struct stmfts_data *sdata;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C |
						I2C_FUNC_SMBUS_BYTE_DATA |
						I2C_FUNC_SMBUS_I2C_BLOCK))
		return -ENODEV;

	sdata = devm_kzalloc_obj(dev, *sdata);
	if (!sdata)
		return -ENOMEM;

	i2c_set_clientdata(client, sdata);

	sdata->client = client;
	mutex_init(&sdata->mutex);
	init_completion(&sdata->cmd_done);

	err = devm_regulator_bulk_get_const(dev,
					    ARRAY_SIZE(stmfts_supplies),
					    stmfts_supplies,
					    &sdata->supplies);
	if (err)
		return err;

	sdata->reset_gpio = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(sdata->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(sdata->reset_gpio),
				     "Failed to get GPIO 'reset'\n");

	sdata->input = devm_input_allocate_device(dev);
	if (!sdata->input)
		return -ENOMEM;

	sdata->input->name = STMFTS_DEV_NAME;
	sdata->input->id.bustype = BUS_I2C;
	sdata->input->open = stmfts_input_open;
	sdata->input->close = stmfts_input_close;

	input_set_capability(sdata->input, EV_ABS, ABS_MT_POSITION_X);
	input_set_capability(sdata->input, EV_ABS, ABS_MT_POSITION_Y);
	touchscreen_parse_properties(sdata->input, true, &sdata->prop);

	input_set_abs_params(sdata->input, ABS_MT_TOUCH_MAJOR, 0, 255, 0, 0);
	input_set_abs_params(sdata->input, ABS_MT_TOUCH_MINOR, 0, 255, 0, 0);
	input_set_abs_params(sdata->input, ABS_MT_PRESSURE, 0, 255, 0, 0);

	err = stmfts5_setup_input(sdata);
	if (err)
		return err;

	input_set_drvdata(sdata->input, sdata);

	/*
	 * stmfts_power_on expects interrupt to be disabled, but
	 * at this point the device is still off and I do not trust
	 * the status of the irq line that can generate some spurious
	 * interrupts. To be on the safe side it's better to not enable
	 * the interrupts during their request.
	 */
	err = devm_request_threaded_irq(dev, client->irq,
					NULL, stmfts_irq_handler,
					IRQF_ONESHOT | IRQF_NO_AUTOEN,
					"stmfts5_irq", sdata);
	if (err)
		return err;

	dev_dbg(dev, "initializing ST-Microelectronics FTS5...\n");

	err = stmfts_power_on(sdata);
	if (err)
		return err;

	err = devm_add_action_or_reset(dev, stmfts_power_off, sdata);
	if (err)
		return err;

	pm_runtime_enable(dev);
	device_enable_async_suspend(dev);

	return input_register_device(sdata->input);

	return 0;
}

static void stmfts_remove(struct i2c_client *client)
{
	pm_runtime_disable(&client->dev);
}

static int stmfts_runtime_suspend(struct device *dev)
{
	struct stmfts_data *sdata = dev_get_drvdata(dev);
	int ret;

	ret = i2c_smbus_write_byte(sdata->client, STMFTS_SLEEP_IN);
	if (ret)
		dev_warn(dev, "failed to suspend device: %d\n", ret);

	return ret;
}

static int stmfts_runtime_resume(struct device *dev)
{
	struct stmfts_data *sdata = dev_get_drvdata(dev);
	struct i2c_client *client = sdata->client;
	u8 int_enable_cmd[4] = { 0xB6, 0x00, 0x2C, 0x01 };
	int err;

	err = i2c_smbus_write_byte(client, STMFTS_SLEEP_OUT);
	if (err)
		goto err_out;

	msleep(20);

	/* Perform capacitance tuning after wakeup */
	err = i2c_smbus_write_byte(client, STMFTS_MS_CX_TUNING);
	if (err)
		dev_warn(dev, "MS_CX_TUNING failed: %d\n", err);
	msleep(20);

	err = i2c_smbus_write_byte(client, STMFTS_SS_CX_TUNING);
	if (err)
		dev_warn(dev, "SS_CX_TUNING failed: %d\n", err);
	msleep(20);

	/* Force calibration */
	err = i2c_smbus_write_byte(client, STMFTS_FULL_FORCE_CALIBRATION);
	if (err)
		dev_warn(dev, "FORCE_CALIBRATION failed: %d\n", err);
	msleep(50);

	/* Enable controller interrupts */
	err = i2c_master_send(client, int_enable_cmd, sizeof(int_enable_cmd));
	if (err != sizeof(int_enable_cmd)) {
		err = err < 0 ? err : -EIO;
		goto err_out;
	}

	msleep(20);

	return 0;

err_out:
	dev_err(dev, "failed to resume device: %d\n", err);
	return err;
}

static int stmfts_suspend(struct device *dev)
{
	struct stmfts_data *sdata = dev_get_drvdata(dev);

	stmfts_power_off(sdata);

	return 0;
}

static int stmfts_resume(struct device *dev)
{
	struct stmfts_data *sdata = dev_get_drvdata(dev);
	int err;

	err = stmfts_power_on(sdata);
	if (err)
		return err;

	/*
	 * stmfts_power_on() leaves the controller in sleep mode. If the
	 * input device is open, runtime PM still considers the device
	 * active and will not wake it up again, so redo the runtime
	 * resume sequence and re-enable scanning here.
	 */
	guard(mutex)(&sdata->input->mutex);

	if (!input_device_enabled(sdata->input))
		return 0;

	err = stmfts_runtime_resume(dev);
	if (err)
		return err;

	return stmfts5_set_scan(sdata, true);
}

static const struct dev_pm_ops stmfts_pm_ops = {
	SYSTEM_SLEEP_PM_OPS(stmfts_suspend, stmfts_resume)
	RUNTIME_PM_OPS(stmfts_runtime_suspend, stmfts_runtime_resume, NULL)
};

static const struct of_device_id stmfts_of_match[] = {
	{ .compatible = "st,stmfts5" },
	{ },
};
MODULE_DEVICE_TABLE(of, stmfts_of_match);

static const struct i2c_device_id stmfts_id[] = {
	{ .name = "stmfts5" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, stmfts_id);

/*
 * Probed synchronously: a board that may carry either of two controllers
 * describes both on one reset line and one interrupt, and the one that is
 * absent must have given them back before the other asks for them.
 */
static struct i2c_driver stmfts_driver = {
	.driver = {
		.name = STMFTS_DEV_NAME,
		.of_match_table = stmfts_of_match,
		.pm = pm_ptr(&stmfts_pm_ops),
	},
	.probe = stmfts_probe,
	.remove = stmfts_remove,
	.id_table = stmfts_id,
};

module_i2c_driver(stmfts_driver);

MODULE_AUTHOR("Andi Shyti <andi.shyti@samsung.com>");
MODULE_AUTHOR("David Heidelberg <david@ixit.cz>");
MODULE_AUTHOR("Petr Hodina <petr.hodina@protonmail.com>");
MODULE_DESCRIPTION("STMicroelectronics FTS5 Touch Screen");
MODULE_LICENSE("GPL");
