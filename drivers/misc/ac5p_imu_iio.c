// SPDX-License-Identifier: GPL-2.0-only
/*
 * AC5P virtual IMU IIO bridge.
 *
 * The AC5P IMU (TDK ICM4x6xx) is owned by the ADSP SSC stack, not the AP.
 * The stock Android sensor HAL (android.hardware.sensors@2.1-ac5p) reads an
 * IIO device named "inv-icm42600". This module registers that IIO device and
 * exposes accel/gyro raw + scale channels.
 *
 * Sample layout written to /dev/ac5p_imu (24 bytes, native endian):
 *   s32 accel[3]; // in units of ACCEL_SCALE (m/s^2 per LSB)
 *   s32 gyro[3];  // in units of GYRO_SCALE  (rad/s per LSB)
 */
#include <linux/fs.h>
#include <linux/iio/iio.h>
#include <linux/limits.h>
#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <linux/module.h>
#include <linux/timekeeping.h>
#include <linux/uaccess.h>

#define ACC5P_IMU_NAME "inv-icm42600"

/*
 * SSC-to-Android coordinate transform for AC5P rear touchscreen:
 *   mount_rotation=270 rotates around Z so upright portrait is +Y.
 *   flip_xz=1 applies a 180-degree proper rotation around Y (negating X and Z,
 *   det=+1) so +Z faces out of the rear touchscreen and +X points to its right.
 */
static unsigned int mount_rotation = 270;
module_param(mount_rotation, uint, 0444);
MODULE_PARM_DESC(mount_rotation,
		 "Counterclockwise SSC-to-Android Z rotation in degrees: 0, 90, 180, or 270");

static unsigned int flip_xz = 0;
module_param(flip_xz, uint, 0644);
MODULE_PARM_DESC(flip_xz,
		 "Apply 180-degree Y-axis rotation (negate X and Z, det=+1) for rear screen: 0 or 1");

#define AC5P_ACCEL_SCALE_MICRO 599 /* 0.000599 m/s^2 per LSB */
#define AC5P_GYRO_SCALE_MICRO  1065 /* 0.001065 rad/s per LSB */

static unsigned int sample_max_age_ms = 250;
module_param(sample_max_age_ms, uint, 0644);
MODULE_PARM_DESC(sample_max_age_ms,
		 "Maximum sample age in milliseconds (0 expires immediately)");

struct ac5p_imu_sample {
	s32 accel[3];
	s32 gyro[3];
};

static int ac5p_imu_rotate_axis(s32 value, bool negate, s32 *rotated)
{
	if (negate && value == S32_MIN)
		return -ERANGE;

	*rotated = negate ? -value : value;
	return 0;
}

static int ac5p_imu_rotate_vector(const s32 source[3], s32 destination[3])
{
	unsigned int rotation = READ_ONCE(mount_rotation);
	bool do_flip_xz = READ_ONCE(flip_xz) != 0;
	s32 tx, ty, tz;
	int ret;

	switch (rotation) {
	case 0:
		tx = source[0];
		ty = source[1];
		tz = source[2];
		break;
	case 90:
		ret = ac5p_imu_rotate_axis(source[1], true, &tx);
		if (ret)
			return ret;
		ty = source[0];
		tz = source[2];
		break;
	case 180:
		ret = ac5p_imu_rotate_axis(source[0], true, &tx);
		if (ret)
			return ret;
		ret = ac5p_imu_rotate_axis(source[1], true, &ty);
		if (ret)
			return ret;
		tz = source[2];
		break;
	case 270:
		tx = source[1];
		ret = ac5p_imu_rotate_axis(source[0], true, &ty);
		if (ret)
			return ret;
		tz = source[2];
		break;
	default:
		return -EINVAL;
	}

	if (do_flip_xz) {
		ret = ac5p_imu_rotate_axis(tx, true, &tx);
		if (ret)
			return ret;
		ret = ac5p_imu_rotate_axis(tz, true, &tz);
		if (ret)
			return ret;
	}

	destination[0] = tx;
	destination[1] = ty;
	destination[2] = tz;
	return 0;
}

struct ac5p_imu_iio {
	struct mutex lock;
	struct ac5p_imu_sample sample;
	u64 last_update_ns;
	bool sample_valid;
	struct miscdevice misc;
};

static const struct iio_chan_spec ac5p_imu_channels[] = {
	{
		.type = IIO_ACCEL,
		.modified = 1,
		.channel2 = IIO_MOD_X,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
		.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),
	},
	{
		.type = IIO_ACCEL,
		.modified = 1,
		.channel2 = IIO_MOD_Y,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
		.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),
	},
	{
		.type = IIO_ACCEL,
		.modified = 1,
		.channel2 = IIO_MOD_Z,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
		.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),
	},
	{
		.type = IIO_ANGL_VEL,
		.modified = 1,
		.channel2 = IIO_MOD_X,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
		.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),
	},
	{
		.type = IIO_ANGL_VEL,
		.modified = 1,
		.channel2 = IIO_MOD_Y,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
		.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),
	},
	{
		.type = IIO_ANGL_VEL,
		.modified = 1,
		.channel2 = IIO_MOD_Z,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
		.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),
	},
};

static int ac5p_imu_read_raw(struct iio_dev *indio_dev,
			     struct iio_chan_spec const *chan,
			     int *val, int *val2, long mask)
{
	struct ac5p_imu_iio *imu = iio_priv(indio_dev);
	int axis;

	if (chan->channel2 < IIO_MOD_X || chan->channel2 > IIO_MOD_Z)
		return -EINVAL;
	axis = chan->channel2 - IIO_MOD_X;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		mutex_lock(&imu->lock);
		if (!imu->sample_valid ||
		    ktime_get_boottime_ns() - imu->last_update_ns >=
		    (u64)READ_ONCE(sample_max_age_ms) * NSEC_PER_MSEC) {
			mutex_unlock(&imu->lock);
			return -EAGAIN;
		}
		if (chan->type == IIO_ACCEL)
			*val = imu->sample.accel[axis];
		else if (chan->type == IIO_ANGL_VEL)
			*val = imu->sample.gyro[axis];
		else {
			mutex_unlock(&imu->lock);
			return -EINVAL;
		}
		mutex_unlock(&imu->lock);
		return IIO_VAL_INT;

	case IIO_CHAN_INFO_SCALE:
		if (chan->type == IIO_ACCEL) {
			*val = 0;
			*val2 = AC5P_ACCEL_SCALE_MICRO;
		} else if (chan->type == IIO_ANGL_VEL) {
			*val = 0;
			*val2 = AC5P_GYRO_SCALE_MICRO;
		} else {
			return -EINVAL;
		}
		return IIO_VAL_INT_PLUS_MICRO;

	default:
		return -EINVAL;
	}
}

static const struct iio_info ac5p_imu_info = {
	.read_raw = ac5p_imu_read_raw,
};

static ssize_t ac5p_imu_write(struct file *file, const char __user *buf,
			      size_t count, loff_t *ppos)
{
	struct ac5p_imu_iio *imu = container_of(file->private_data,
						struct ac5p_imu_iio, misc);
	struct ac5p_imu_sample sample;
	struct ac5p_imu_sample oriented;
	int ret;

	if (count != sizeof(sample))
		return -EINVAL;
	if (copy_from_user(&sample, buf, sizeof(sample)))
		return -EFAULT;
	ret = ac5p_imu_rotate_vector(sample.accel, oriented.accel);
	if (ret)
		return ret;
	ret = ac5p_imu_rotate_vector(sample.gyro, oriented.gyro);
	if (ret)
		return ret;

	mutex_lock(&imu->lock);
	imu->sample = oriented;
	imu->last_update_ns = ktime_get_boottime_ns();
	imu->sample_valid = true;
	mutex_unlock(&imu->lock);
	return count;
}

static const struct file_operations ac5p_imu_fops = {
	.owner = THIS_MODULE,
	.write = ac5p_imu_write,
};

static struct iio_dev *ac5p_imu_iio_dev;

static int __init ac5p_imu_iio_init(void)
{
	struct iio_dev *indio_dev;
	struct ac5p_imu_iio *imu;
	int ret;

	if (mount_rotation != 0 && mount_rotation != 90 &&
	    mount_rotation != 180 && mount_rotation != 270)
		return -EINVAL;

	indio_dev = iio_device_alloc(NULL, sizeof(*imu));
	if (!indio_dev)
		return -ENOMEM;

	imu = iio_priv(indio_dev);
	mutex_init(&imu->lock);

	indio_dev->name = ACC5P_IMU_NAME;
	indio_dev->info = &ac5p_imu_info;
	indio_dev->channels = ac5p_imu_channels;
	indio_dev->num_channels = ARRAY_SIZE(ac5p_imu_channels);
	indio_dev->modes = INDIO_DIRECT_MODE;

	ret = iio_device_register(indio_dev);
	if (ret) {
		pr_err("ac5p_imu: iio_device_register failed: %d\n", ret);
		iio_device_free(indio_dev);
		return ret;
	}
	ac5p_imu_iio_dev = indio_dev;

	imu->misc.minor = MISC_DYNAMIC_MINOR;
	imu->misc.name = "ac5p_imu";
	imu->misc.fops = &ac5p_imu_fops;
	ret = misc_register(&imu->misc);
	if (ret) {
		pr_err("ac5p_imu: misc_register failed: %d\n", ret);
		iio_device_unregister(indio_dev);
		iio_device_free(indio_dev);
		ac5p_imu_iio_dev = NULL;
		return ret;
	}

	pr_info("ac5p_imu: virtual IIO '%s' registered (/dev/ac5p_imu)\n",
		ACC5P_IMU_NAME);
	pr_info("ac5p_imu: applied %u-degree Z rotation, flip_xz=%u\n",
		mount_rotation, flip_xz ? 1U : 0U);
	return 0;
}

static void __exit ac5p_imu_iio_exit(void)
{
	struct ac5p_imu_iio *imu;

	if (!ac5p_imu_iio_dev)
		return;
	imu = iio_priv(ac5p_imu_iio_dev);
	misc_deregister(&imu->misc);
	iio_device_unregister(ac5p_imu_iio_dev);
	iio_device_free(ac5p_imu_iio_dev);
	ac5p_imu_iio_dev = NULL;
}

module_init(ac5p_imu_iio_init);
module_exit(ac5p_imu_iio_exit);

MODULE_DESCRIPTION("AC5P virtual IIO bridge for SSC-owned ICM4x6xx IMU");
MODULE_LICENSE("GPL");
MODULE_ALIAS("iio:ac5p_imu_iio");
