#ifndef WATERLINK_IO_H
#define WATERLINK_IO_H

/* Reads up to n bytes, or fewer only at the end of the file. Answers the count, or a negative error. */
static bipolar link_read_all(bipolar handle, p8 address_to into, positive n)
{
        positive done = 0;

        while (done < n)
        {
                bipolar got = system_read_retry((positive)handle, into + done, n - done);

                if (got < 0)
                        return got;
                if (got == 0)
                        break;
                done += (positive)got;
        }
        return (bipolar)done;
}

#endif
