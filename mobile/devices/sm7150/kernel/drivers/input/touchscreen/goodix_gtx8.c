// SPDX-License-Identifier: GPL-2.0-only
/*
 * Driver for Goodix GTX8 Touchscreens
 *
 * Copyright (c) 2019 - 2020 Goodix, Inc.
 * Copyright (C) 2023 Linaro Ltd.
 * Copyright (c) 2025 Aelin Reidel <aelin@mainlining.org>
 *
 * Based on gtx8_driver_linux vendor driver and goodix_berlin kernel driver.
 *
 * The driver currently relies on the pre-flashed firmware and only supports
 * Normandy / Yellowstone ICs.
 * Pen support is also missing.
 */
#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/input/touchscreen.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/pm.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/sizes.h>
#include <linux/types.h>
#include <linux/unaligned.h>

#define GOODIX_GTX8_NORMAL_RESET_DELAY_MS	100
#define GOODIX_GTX8_POWER_ON_DELAY_MS		300

#define GOODIX_GTX8_TOUCH_EVENT			BIT(7)
#define GOODIX_GTX8_REQUEST_EVENT		BIT(6)
#define GOODIX_GTX8_TOUCH_COUNT_MASK		GENMASK(3, 0)
#define GOODIX_GTX8_FINGER_ID_MASK_NORMANDY	GENMASK(3, 0)
#define GOODIX_GTX8_PEN_FLAG_NORMANDY		BIT(7)
#define GOODIX_GTX8_FINGER_ID_MASK_YELLOWSTONE	GENMASK(7, 4)

#define GOODIX_GTX8_MAX_TOUCH			10
#define GOODIX_GTX8_CHECKSUM_SIZE		sizeof(u16)

#define GOODIX_GTX8_FW_VERSION_ADDR_NORMANDY	0x4535
#define GOODIX_GTX8_FW_VERSION_ADDR_YELLOWSTONE	0x4022
#define GOODIX_GTX8_TOUCH_DATA_ADDR_NORMANDY	0x4100
#define GOODIX_GTX8_TOUCH_DATA_ADDR_YELLOWSTONE	0x4180

#define GOODIX_GTX8_MAX_TRANSFER_SIZE			256

enum goodix_gtx8_ic_type {
	IC_TYPE_NORMANDY,
	IC_TYPE_YELLOWSTONE,
};

struct goodix_gtx8_ic_data {
	size_t event_size;
	/*
	 * This is technically not the firmware version address
	 * referenced in the vendor driver, but rather the
	 * address of the product ID part. The meaning of the
	 * other parts is unknown and they are therefore omitted
	 * for now.
	 */
	int fw_version_addr;
	size_t header_size;
	enum goodix_gtx8_ic_type ic_type;
	char product_id[4];
	int touch_data_addr;
};

struct goodix_gtx8_header_normandy {
	u8 status;
	/* Only the lower 4 bits are actually used */
	u8 touch_num;
};
#define GOODIX_GTX8_HEADER_SIZE_NORMANDY \
	sizeof(struct goodix_gtx8_header_normandy)

struct goodix_gtx8_header_yellowstone {
	u8 status;
	/* Most likely unused */
	u8 __unknown1;
	/* Only the lower 4 bits are actually used */
	u8 touch_num;
	/* Most likely unused */
	u8 __unknown2[3];
	__be16 checksum;
} __packed;
#define GOODIX_GTX8_HEADER_SIZE_YELLOWSTONE \
	sizeof(struct goodix_gtx8_header_yellowstone)

struct goodix_gtx8_touch_normandy {
	/*
	 * The lower 4 bits are the contact ID, bit 7 marks a pen
	 * contact.
	 */
	u8 finger_id;
	__le16 x;
	__le16 y;
	u8 w;
	u8 __unknown[2];
} __packed;

struct goodix_gtx8_touch_yellowstone {
	/*
	 * Only the upper 4 bits are used, lower 4 bits are
	 * probably the sensor ID.
	 */
	u8 finger_id;
	u8 __unknown1;
	__be16 x;
	__be16 y;
	/*
	 * Vendor driver claims that this is a single __be16,
	 * but testing shows that it likely isn't.
	 */
	u8 __unknown2;
	u8 w;
} __packed;

union goodix_gtx8_touch {
	struct goodix_gtx8_touch_normandy normandy;
	struct goodix_gtx8_touch_yellowstone yellowstone;
};
#define GOODIX_GTX8_TOUCH_SIZE		sizeof(union goodix_gtx8_touch)

struct goodix_gtx8_event_normandy {
	struct goodix_gtx8_header_normandy hdr;
	/* The touch records follow the header */
	u8 data[GOODIX_GTX8_TOUCH_SIZE * GOODIX_GTX8_MAX_TOUCH +
		GOODIX_GTX8_CHECKSUM_SIZE];
};
#define GOODIX_GTX8_EVENT_SIZE_NORMANDY \
	sizeof(struct goodix_gtx8_event_normandy)

struct goodix_gtx8_event_yellowstone {
	struct goodix_gtx8_header_yellowstone hdr;
	/* The touch records follow the header */
	u8 data[GOODIX_GTX8_TOUCH_SIZE * GOODIX_GTX8_MAX_TOUCH +
		GOODIX_GTX8_CHECKSUM_SIZE];
};
#define GOODIX_GTX8_EVENT_SIZE_YELLOWSTONE \
	sizeof(struct goodix_gtx8_event_yellowstone)

struct goodix_gtx8_fw_version {
	/* 4 digits IC number */
	char product_id[4];
	/* Most likely unused */
	u8 __unknown[4];
	/* Four components version number */
	u8 fw_version[4];
};

struct goodix_gtx8_core {
	struct device *dev;
	struct regmap *regmap;
	struct regulator *avdd;
	struct regulator *vddio;
	struct gpio_desc *reset_gpio;
	struct touchscreen_properties props;
	struct goodix_gtx8_fw_version fw_version;
	struct input_dev *input_dev;
	int irq;
	const struct goodix_gtx8_ic_data *ic_data;
	u8 *event_buffer;
	bool powered;
};

static const struct regmap_config goodix_gtx8_regmap_conf = {
	.reg_bits = 16,
	.val_bits = 8,
	.max_raw_read = GOODIX_GTX8_MAX_TRANSFER_SIZE,
	.max_raw_write = GOODIX_GTX8_MAX_TRANSFER_SIZE,
};

static bool goodix_gtx8_checksum_valid_normandy(const u8 *data, int size)
{
	u8 cal_checksum = 0;
	int i;

	if (size < GOODIX_GTX8_CHECKSUM_SIZE)
		return false;

	for (i = 0; i < size; i++)
		cal_checksum += data[i];

	return cal_checksum == 0;
}

static bool goodix_gtx8_checksum_valid_yellowstone(const u8 *data, int size)
{
	u16 cal_checksum = 0;
	u16 r_checksum;
	int i;

	if (size < GOODIX_GTX8_CHECKSUM_SIZE)
		return false;

	for (i = 0; i < size - GOODIX_GTX8_CHECKSUM_SIZE; i++)
		cal_checksum += data[i];

	r_checksum = get_unaligned_be16(&data[i]);

	return cal_checksum == r_checksum;
}

static int goodix_gtx8_get_remaining_contacts(struct goodix_gtx8_core *cd,
					      int n)
{
	/*
	 * The first read fetched the header, one contact and two more
	 * bytes that would be the checksum if there were only one
	 * contact. With more, those two bytes are already the start of
	 * the second contact, so reading (n - 1) contacts from past them
	 * ends exactly at the end of the real checksum.
	 */
	size_t offset = cd->ic_data->header_size + GOODIX_GTX8_TOUCH_SIZE +
			GOODIX_GTX8_CHECKSUM_SIZE;
	u32 addr = cd->ic_data->touch_data_addr + offset;
	int error;

	error = regmap_raw_read(cd->regmap, addr, &cd->event_buffer[offset],
				(n - 1) * GOODIX_GTX8_TOUCH_SIZE);
	if (error) {
		dev_err_ratelimited(cd->dev, "failed to get touch data, %d\n",
				    error);
		return error;
	}

	return 0;
}

static void goodix_gtx8_report_state(struct goodix_gtx8_core *cd, u8 touch_num,
				     union goodix_gtx8_touch *touch_data)
{
	union goodix_gtx8_touch *t;
	unsigned int finger_id;
	u16 x, y;
	u8 w;
	int i;

	for (i = 0; i < touch_num; i++) {
		t = &touch_data[i];

		if (cd->ic_data->ic_type == IC_TYPE_NORMANDY) {
			/* Pen contacts are not reported yet */
			if (t->normandy.finger_id & GOODIX_GTX8_PEN_FLAG_NORMANDY)
				continue;

			finger_id = FIELD_GET(GOODIX_GTX8_FINGER_ID_MASK_NORMANDY,
					      t->normandy.finger_id);
			x = le16_to_cpu(t->normandy.x);
			y = le16_to_cpu(t->normandy.y);
			w = t->normandy.w;
		} else {
			finger_id = FIELD_GET(GOODIX_GTX8_FINGER_ID_MASK_YELLOWSTONE,
					      t->yellowstone.finger_id);
			x = be16_to_cpu(t->yellowstone.x);
			y = be16_to_cpu(t->yellowstone.y);
			w = t->yellowstone.w;
		}

		if (finger_id >= GOODIX_GTX8_MAX_TOUCH) {
			dev_warn_ratelimited(cd->dev, "invalid finger id %u\n",
					     finger_id);
			continue;
		}

		input_mt_slot(cd->input_dev, finger_id);
		input_mt_report_slot_state(cd->input_dev, MT_TOOL_FINGER, true);
		touchscreen_report_pos(cd->input_dev, &cd->props, x, y, true);
		input_report_abs(cd->input_dev, ABS_MT_TOUCH_MAJOR, w);
	}

	input_mt_sync_frame(cd->input_dev);
	input_sync(cd->input_dev);
}

static void goodix_gtx8_touch_handler(struct goodix_gtx8_core *cd, u8 touch_num,
				      union goodix_gtx8_touch *touch_data)
{
	int error;

	touch_num = FIELD_GET(GOODIX_GTX8_TOUCH_COUNT_MASK, touch_num);

	if (touch_num > GOODIX_GTX8_MAX_TOUCH) {
		dev_warn_ratelimited(cd->dev, "invalid touch num %d\n",
				     touch_num);
		return;
	}

	if (touch_num > 1) {
		/* read additional contact data if more than 1 touch event */
		error = goodix_gtx8_get_remaining_contacts(cd, touch_num);
		if (error)
			return;
	}

	if (touch_num) {
		/*
		 * Normandy checksum is for the entire read buffer,
		 * Yellowstone is only for the touch data (since header
		 * has a separate checksum)
		 */
		if (cd->ic_data->ic_type == IC_TYPE_NORMANDY) {
			int len = GOODIX_GTX8_HEADER_SIZE_NORMANDY +
				  touch_num * GOODIX_GTX8_TOUCH_SIZE +
				  GOODIX_GTX8_CHECKSUM_SIZE;
			if (!goodix_gtx8_checksum_valid_normandy(
				    cd->event_buffer, len)) {
				dev_err_ratelimited(cd->dev,
						    "touch data checksum error: %*ph\n",
						    len, cd->event_buffer);
				return;
			}
		} else {
			int len = touch_num * GOODIX_GTX8_TOUCH_SIZE +
				  GOODIX_GTX8_CHECKSUM_SIZE;
			if (!goodix_gtx8_checksum_valid_yellowstone(
				    (u8 *)touch_data, len)) {
				dev_err_ratelimited(cd->dev,
						    "touch data checksum error: %*ph\n",
						    len, (u8 *)touch_data);
				return;
			}
		}
	}

	goodix_gtx8_report_state(cd, touch_num, touch_data);
}

static irqreturn_t goodix_gtx8_irq(int irq, void *data)
{
	struct goodix_gtx8_core *cd = data;
	struct goodix_gtx8_event_normandy *ev_normandy;
	struct goodix_gtx8_event_yellowstone *ev_yellowstone;
	union goodix_gtx8_touch *touch_data;
	int error;
	u8 status, touch_num;

	error = regmap_raw_read(
		cd->regmap, cd->ic_data->touch_data_addr, cd->event_buffer,
		cd->ic_data->header_size + GOODIX_GTX8_TOUCH_SIZE +
			GOODIX_GTX8_CHECKSUM_SIZE);
	if (error) {
		dev_warn_ratelimited(
			cd->dev, "failed to get event head data: %d\n", error);
		return IRQ_NONE;
	}

	/*
	 * Both IC types have the same data in the header, just at different
	 * offsets
	 */
	if (cd->ic_data->ic_type == IC_TYPE_NORMANDY) {
		ev_normandy =
			(struct goodix_gtx8_event_normandy *)cd->event_buffer;
		status = ev_normandy->hdr.status;
		touch_num = ev_normandy->hdr.touch_num;
		touch_data = (union goodix_gtx8_touch *)ev_normandy->data;
	} else {
		ev_yellowstone = (struct goodix_gtx8_event_yellowstone *)
					 cd->event_buffer;
		status = ev_yellowstone->hdr.status;
		touch_num = ev_yellowstone->hdr.touch_num;
		touch_data = (union goodix_gtx8_touch *)ev_yellowstone->data;
	}

	if (status == 0)
		return IRQ_NONE;

	/* Yellowstone ICs have a checksum for the header */
	if (cd->ic_data->ic_type == IC_TYPE_YELLOWSTONE &&
	    !goodix_gtx8_checksum_valid_yellowstone(
		    cd->event_buffer, GOODIX_GTX8_HEADER_SIZE_YELLOWSTONE)) {
		dev_warn_ratelimited(cd->dev,
				     "touch head checksum error: %*ph\n",
				     (int)GOODIX_GTX8_HEADER_SIZE_YELLOWSTONE,
				     cd->event_buffer);
		goto out_clear;
	}

	if (status & GOODIX_GTX8_TOUCH_EVENT)
		goodix_gtx8_touch_handler(cd, touch_num, touch_data);

	if (status & GOODIX_GTX8_REQUEST_EVENT) {
		/*
		 * All configs seen so far either set the firmware request
		 * address to 0 (Normandy) or have it equal the touch data
		 * address (Yellowstone). Neither seems correct, and this
		 * is not testable. Therefore it is currently omitted.
		 */
		dev_dbg(cd->dev, "received request event, ignoring\n");
	}

out_clear:
	/* Clear up status field */
	regmap_write(cd->regmap, cd->ic_data->touch_data_addr, 0);

	return IRQ_HANDLED;
}

static int goodix_gtx8_input_dev_config(struct goodix_gtx8_core *cd)
{
	struct input_dev *input_dev;

	input_dev = devm_input_allocate_device(cd->dev);
	if (!input_dev)
		return -ENOMEM;

	cd->input_dev = input_dev;
	input_set_drvdata(input_dev, cd);

	input_dev->name = "Goodix GTX8 Capacitive TouchScreen";
	input_dev->phys = "input/ts";
	input_dev->id.bustype = BUS_I2C;

	input_set_abs_params(cd->input_dev, ABS_MT_POSITION_X, 0, SZ_64K - 1, 0,
			     0);
	input_set_abs_params(cd->input_dev, ABS_MT_POSITION_Y, 0, SZ_64K - 1, 0,
			     0);
	input_set_abs_params(cd->input_dev, ABS_MT_TOUCH_MAJOR, 0, 255, 0, 0);

	touchscreen_parse_properties(cd->input_dev, true, &cd->props);

	/* The panel is the touch surface: contacts sit on the screen. */
	__set_bit(INPUT_PROP_DIRECT, cd->input_dev->propbit);

	return input_mt_init_slots(cd->input_dev, GOODIX_GTX8_MAX_TOUCH,
				   INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
}

static int goodix_gtx8_read_version(struct goodix_gtx8_core *cd)
{
	int error;

	/*
	 * The vendor driver reads a whole lot more data to calculate and
	 * verify a checksum. Without documentation, we don't know what
	 * most of that data is, so we only read the parts we know about
	 * and instead ensure their values are as expected
	 */
	error = regmap_raw_read(cd->regmap, cd->ic_data->fw_version_addr,
				&cd->fw_version, sizeof(cd->fw_version));
	if (error) {
		dev_err(cd->dev, "error reading fw version, %d\n", error);
		return error;
	}

	/*
	 * Since we don't verify the checksum, do a basic check that the
	 * product ID meets expectations
	 */
	if (memcmp(cd->fw_version.product_id, cd->ic_data->product_id,
		   sizeof(cd->fw_version.product_id))) {
		dev_err(cd->dev, "unexpected product ID, got: %c%c%c%c\n",
			cd->fw_version.product_id[0],
			cd->fw_version.product_id[1],
			cd->fw_version.product_id[2],
			cd->fw_version.product_id[3]);
		return -ENODEV;
	}

	return 0;
}

static int goodix_gtx8_dev_confirm(struct goodix_gtx8_core *cd)
{
	u8 rx_buf[1];
	int retry = 3;
	int error;

	do {
		/*
		 * test_addr appears to always be the touch_data_addr for
		 * Normandy, but it doesn't really matter since all we
		 * need is a valid address
		 */
		error = regmap_raw_read(cd->regmap,
					cd->ic_data->touch_data_addr, rx_buf,
					sizeof(rx_buf));
		if (!error)
			return 0;

		usleep_range(5000, 5100);
	} while (--retry);

	dev_err(cd->dev, "device confirm failed: %d\n", error);

	return error;
}

static int goodix_gtx8_power_on(struct goodix_gtx8_core *cd)
{
	int error;

	error = regulator_enable(cd->vddio);
	if (error) {
		dev_err(cd->dev, "Failed to enable VDDIO: %d\n", error);
		return error;
	}

	error = regulator_enable(cd->avdd);
	if (error) {
		dev_err(cd->dev, "Failed to enable AVDD: %d\n", error);
		goto err_vddio_disable;
	}

	/* Vendors usually configure the power on delay as 300ms */
	msleep(GOODIX_GTX8_POWER_ON_DELAY_MS);

	gpiod_set_value_cansleep(cd->reset_gpio, 0);

	/* Vendor waits 5ms for firmware to initialize */
	usleep_range(5000, 5100);

	error = goodix_gtx8_dev_confirm(cd);
	if (error)
		goto err_dev_reset;

	/* Vendor waits 100ms for firmware to fully boot */
	msleep(GOODIX_GTX8_NORMAL_RESET_DELAY_MS);

	cd->powered = true;

	return 0;

err_dev_reset:
	gpiod_set_value_cansleep(cd->reset_gpio, 1);
	regulator_disable(cd->avdd);
err_vddio_disable:
	regulator_disable(cd->vddio);
	return error;
}

static void goodix_gtx8_power_off(struct goodix_gtx8_core *cd)
{
	/* Off already when a resume could not power the device on */
	if (!cd->powered)
		return;

	cd->powered = false;
	gpiod_set_value_cansleep(cd->reset_gpio, 1);
	regulator_disable(cd->avdd);
	regulator_disable(cd->vddio);
}

static int goodix_gtx8_suspend(struct device *dev)
{
	struct goodix_gtx8_core *cd = dev_get_drvdata(dev);

	/* The interrupt is off already when the last resume failed */
	if (!cd->powered)
		return 0;

	disable_irq(cd->irq);
	goodix_gtx8_power_off(cd);

	return 0;
}

static int goodix_gtx8_resume(struct device *dev)
{
	struct goodix_gtx8_core *cd = dev_get_drvdata(dev);
	int error;

	/*
	 * A failed power on leaves the device off with its interrupt
	 * disabled, as suspend left it.
	 */
	error = goodix_gtx8_power_on(cd);
	if (error)
		return error;

	enable_irq(cd->irq);

	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(goodix_gtx8_pm_ops, goodix_gtx8_suspend,
				goodix_gtx8_resume);

static void goodix_gtx8_power_off_act(void *data)
{
	struct goodix_gtx8_core *cd = data;

	goodix_gtx8_power_off(cd);
}

static int goodix_gtx8_probe(struct i2c_client *client)
{
	struct goodix_gtx8_core *cd;
	struct regmap *regmap;
	int error;

	cd = devm_kzalloc(&client->dev, sizeof(*cd), GFP_KERNEL);
	if (!cd)
		return -ENOMEM;

	regmap = devm_regmap_init_i2c(client, &goodix_gtx8_regmap_conf);
	if (IS_ERR(regmap))
		return PTR_ERR(regmap);

	cd->dev = &client->dev;
	cd->irq = client->irq;
	cd->regmap = regmap;
	cd->ic_data = i2c_get_match_data(client);
	if (!cd->ic_data)
		return -ENODEV;

	cd->event_buffer =
		devm_kzalloc(cd->dev, cd->ic_data->event_size, GFP_KERNEL);
	if (!cd->event_buffer)
		return -ENOMEM;

	cd->reset_gpio =
		devm_gpiod_get_optional(cd->dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(cd->reset_gpio))
		return dev_err_probe(cd->dev, PTR_ERR(cd->reset_gpio),
				     "Failed to request reset GPIO\n");

	cd->avdd = devm_regulator_get(cd->dev, "avdd");
	if (IS_ERR(cd->avdd))
		return dev_err_probe(cd->dev, PTR_ERR(cd->avdd),
				     "Failed to request AVDD regulator\n");

	cd->vddio = devm_regulator_get(cd->dev, "vddio");
	if (IS_ERR(cd->vddio))
		return dev_err_probe(cd->dev, PTR_ERR(cd->vddio),
				     "Failed to request VDDIO regulator\n");

	error = goodix_gtx8_power_on(cd);
	if (error) {
		dev_err(cd->dev, "failed power on: %d\n", error);
		return error;
	}

	error = devm_add_action_or_reset(cd->dev, goodix_gtx8_power_off_act,
					 cd);
	if (error)
		return error;

	error = goodix_gtx8_read_version(cd);
	if (error) {
		dev_err(cd->dev, "failed to get version info: %d\n", error);
		return error;
	}

	dev_set_drvdata(cd->dev, cd);

	error = goodix_gtx8_input_dev_config(cd);
	if (error) {
		dev_err(cd->dev, "failed to set input device: %d\n", error);
		return error;
	}

	error = devm_request_threaded_irq(cd->dev, cd->irq, NULL,
					  goodix_gtx8_irq,
					  IRQF_ONESHOT | IRQF_NO_AUTOEN,
					  "goodix-gtx8", cd);
	if (error) {
		dev_err(cd->dev, "request threaded IRQ failed: %d\n", error);
		return error;
	}

	error = input_register_device(cd->input_dev);
	if (error) {
		dev_err(cd->dev, "failed to register input device: %d\n",
			error);
		return error;
	}

	/* The interrupt was requested disabled; it is live now the input is registered */
	enable_irq(cd->irq);

	dev_dbg(cd->dev,
		"Goodix GT%c%c%c%c Touchscreen Controller, Version %d.%d.%d.%d\n",
		cd->fw_version.product_id[0], cd->fw_version.product_id[1],
		cd->fw_version.product_id[2], cd->fw_version.product_id[3],
		cd->fw_version.fw_version[0], cd->fw_version.fw_version[1],
		cd->fw_version.fw_version[2], cd->fw_version.fw_version[3]);

	return 0;
}

static const struct goodix_gtx8_ic_data gt9886_data = {
	.event_size = GOODIX_GTX8_EVENT_SIZE_NORMANDY,
	.fw_version_addr = GOODIX_GTX8_FW_VERSION_ADDR_NORMANDY,
	.header_size = GOODIX_GTX8_HEADER_SIZE_NORMANDY,
	.ic_type = IC_TYPE_NORMANDY,
	.product_id = { '9', '8', '8', '6' },
	.touch_data_addr = GOODIX_GTX8_TOUCH_DATA_ADDR_NORMANDY,
};

static const struct goodix_gtx8_ic_data gt9896_data = {
	.event_size = GOODIX_GTX8_EVENT_SIZE_YELLOWSTONE,
	.fw_version_addr = GOODIX_GTX8_FW_VERSION_ADDR_YELLOWSTONE,
	.header_size = GOODIX_GTX8_HEADER_SIZE_YELLOWSTONE,
	.ic_type = IC_TYPE_YELLOWSTONE,
	.product_id = { '9', '8', '9', '6' },
	.touch_data_addr = GOODIX_GTX8_TOUCH_DATA_ADDR_YELLOWSTONE,
};

static const struct i2c_device_id goodix_gtx8_i2c_id[] = {
	{ .name = "gt9886", .driver_data = (kernel_ulong_t)&gt9886_data },
	{ .name = "gt9896", .driver_data = (kernel_ulong_t)&gt9896_data },
	{},
};
MODULE_DEVICE_TABLE(i2c, goodix_gtx8_i2c_id);

static const struct of_device_id goodix_gtx8_of_match[] = {
	{ .compatible = "goodix,gt9886", .data = &gt9886_data },
	{ .compatible = "goodix,gt9896", .data = &gt9896_data },
	{},
};
MODULE_DEVICE_TABLE(of, goodix_gtx8_of_match);

static struct i2c_driver goodix_gtx8_driver = {
	.probe = goodix_gtx8_probe,
	.id_table = goodix_gtx8_i2c_id,
	.driver = {
		.name = "goodix-gtx8",
		.of_match_table = goodix_gtx8_of_match,
		.pm = pm_sleep_ptr(&goodix_gtx8_pm_ops),
	},
};
module_i2c_driver(goodix_gtx8_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Goodix GTX8 Touchscreen driver");
MODULE_AUTHOR("Aelin Reidel <aelin@mainlining.org>");
