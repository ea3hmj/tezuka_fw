// SPDX-License-Identifier: GPL-2.0
/*
 * libre_clock_sync - IIO front-end for the LibreSDR Rev.5 VCTCXO discipline
 * blocks, so libiio clients (iiod, SoapySDR) can read the reference lock
 * state over the network.  Two FPGA variants are supported:
 *
 *  "ad_clock_sync"  (firmware X0426 / libre-sw 40mhz-sync)
 *     0x00 preset, 0x04 offset, 0x08 tuning, 0x0C status (0/1/2)
 *
 *  "tezuka,antsdr"  (Tezuka / maia-hdl vctcxo_lock, libre board)
 *     0x00 control, 0x04 center<<16|manual, 0x08 live DAC, 0x0C ref select,
 *     0x10 status (bit0 locked, bit1 ref_present), 0x18 freq_error (s32)
 *
 * Common attributes (same meaning on both, used by SoapyLibreSDR):
 *   status       0 = acquiring, 1 = no reference, 2 = locked
 *   locked       1 if locked
 *   tuning       DAC value currently applied
 *   mod_version  EA3HMJ modification tag
 * X0426 only:    preset, offset (rw, 12 bit)
 * Tezuka only:   ref_present, freq_error (Hz at 40 MHz, 1 s window),
 *                center, ref_select (rw: 10mhz | pps_in | pps_gps | none)
 *
 * The registers are mapped without claiming the memory region, so the
 * /dev/mem based tools (librecli, gpsdo_boot.sh) keep working.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/mod_devicetable.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/io.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>

#define LCS_VERSION	"2.0"
#define LCS_MOD_TAG	"EA3HMJ-mod 4 (libre_clock_sync " LCS_VERSION ")"

enum lcs_variant { LCS_X0426, LCS_TEZUKA };

/* X0426 ad_clock_sync */
#define ACS_PRESET	0x00
#define ACS_OFFSET	0x04
#define ACS_TUNING	0x08
#define ACS_STATUS	0x0C
#define ACS_DAC_MAX	4095
#define ACS_LOCKED	2

/* Tezuka vctcxo_lock */
#define VL_SET		0x04
#define VL_DAC		0x08
#define VL_REFSEL	0x0C
#define VL_STATUS	0x10
#define VL_FERR		0x18
#define VL_ST_LOCKED	BIT(0)
#define VL_ST_REF	BIT(1)

struct lcs_state {
	void __iomem *base;
	enum lcs_variant variant;
	struct mutex lock;
};

static inline u32 rd(struct lcs_state *st, unsigned int reg)
{
	return readl(st->base + reg);
}

/* 0 acquiring, 1 no reference, 2 locked (X0426 convention) */
static unsigned int lcs_status(struct lcs_state *st)
{
	u32 s;

	if (st->variant == LCS_X0426)
		return rd(st, ACS_STATUS) & 0xFFFF;
	s = rd(st, VL_STATUS);
	if (!(s & VL_ST_REF))
		return 1;
	return (s & VL_ST_LOCKED) ? 2 : 0;
}

static unsigned int lcs_tuning(struct lcs_state *st)
{
	return rd(st, st->variant == LCS_X0426 ? ACS_TUNING : VL_DAC) & 0xFFFF;
}

#define ST(dev) ((struct lcs_state *)iio_priv(dev_to_iio_dev(dev)))

static ssize_t status_show(struct device *d, struct device_attribute *a, char *b)
{ return sysfs_emit(b, "%u\n", lcs_status(ST(d))); }
static ssize_t locked_show(struct device *d, struct device_attribute *a, char *b)
{ return sysfs_emit(b, "%d\n", lcs_status(ST(d)) == ACS_LOCKED); }
static ssize_t tuning_show(struct device *d, struct device_attribute *a, char *b)
{ return sysfs_emit(b, "%u\n", lcs_tuning(ST(d))); }
static ssize_t mod_version_show(struct device *d, struct device_attribute *a, char *b)
{ return sysfs_emit(b, "%s\n", LCS_MOD_TAG); }

/* ---- X0426 only ---- */
static ssize_t acs_show(struct device *d, struct device_attribute *a, char *b)
{
	return sysfs_emit(b, "%u\n",
			  rd(ST(d), to_iio_dev_attr(a)->address) & 0xFFFF);
}

static ssize_t acs_store(struct device *d, struct device_attribute *a,
			 const char *b, size_t len)
{
	struct lcs_state *st = ST(d);
	u32 val;
	int ret = kstrtou32(b, 0, &val);

	if (ret)
		return ret;
	if (val > ACS_DAC_MAX)
		return -EINVAL;
	mutex_lock(&st->lock);
	writel(val, st->base + to_iio_dev_attr(a)->address);
	mutex_unlock(&st->lock);
	return len;
}

/* ---- Tezuka only ---- */
static const char * const vl_refsel_names[] = { "10mhz", "pps_in", "pps_gps", "none" };

static ssize_t ref_present_show(struct device *d, struct device_attribute *a, char *b)
{ return sysfs_emit(b, "%d\n", !!(rd(ST(d), VL_STATUS) & VL_ST_REF)); }
static ssize_t freq_error_show(struct device *d, struct device_attribute *a, char *b)
{ return sysfs_emit(b, "%d\n", (s32)rd(ST(d), VL_FERR)); }
static ssize_t center_show(struct device *d, struct device_attribute *a, char *b)
{ return sysfs_emit(b, "%u\n", (rd(ST(d), VL_SET) >> 16) & 0xFFFF); }

static ssize_t ref_select_show(struct device *d, struct device_attribute *a, char *b)
{ return sysfs_emit(b, "%s\n", vl_refsel_names[rd(ST(d), VL_REFSEL) & 3]); }

static ssize_t ref_select_store(struct device *d, struct device_attribute *a,
				const char *b, size_t len)
{
	struct lcs_state *st = ST(d);
	int i = sysfs_match_string(vl_refsel_names, b);

	if (i < 0)
		return i;
	mutex_lock(&st->lock);
	writel((rd(st, VL_REFSEL) & ~3u) | i, st->base + VL_REFSEL);
	mutex_unlock(&st->lock);
	return len;
}

static ssize_t ref_select_available_show(struct device *d,
					 struct device_attribute *a, char *b)
{ return sysfs_emit(b, "10mhz pps_in pps_gps none\n"); }

static IIO_DEVICE_ATTR_RO(status, 0);
static IIO_DEVICE_ATTR_RO(locked, 0);
static IIO_DEVICE_ATTR_RO(tuning, 0);
static IIO_DEVICE_ATTR_RO(mod_version, 0);
static IIO_DEVICE_ATTR(preset, 0644, acs_show, acs_store, ACS_PRESET);
static IIO_DEVICE_ATTR(offset, 0644, acs_show, acs_store, ACS_OFFSET);
static IIO_DEVICE_ATTR_RO(ref_present, 0);
static IIO_DEVICE_ATTR_RO(freq_error, 0);
static IIO_DEVICE_ATTR_RO(center, 0);
static IIO_DEVICE_ATTR_RW(ref_select, 0);
static IIO_DEVICE_ATTR_RO(ref_select_available, 0);

static struct attribute *acs_attrs[] = {
	&iio_dev_attr_status.dev_attr.attr,
	&iio_dev_attr_locked.dev_attr.attr,
	&iio_dev_attr_tuning.dev_attr.attr,
	&iio_dev_attr_mod_version.dev_attr.attr,
	&iio_dev_attr_preset.dev_attr.attr,
	&iio_dev_attr_offset.dev_attr.attr,
	NULL
};

static struct attribute *vl_attrs[] = {
	&iio_dev_attr_status.dev_attr.attr,
	&iio_dev_attr_locked.dev_attr.attr,
	&iio_dev_attr_tuning.dev_attr.attr,
	&iio_dev_attr_mod_version.dev_attr.attr,
	&iio_dev_attr_ref_present.dev_attr.attr,
	&iio_dev_attr_freq_error.dev_attr.attr,
	&iio_dev_attr_center.dev_attr.attr,
	&iio_dev_attr_ref_select.dev_attr.attr,
	&iio_dev_attr_ref_select_available.dev_attr.attr,
	NULL
};

static const struct attribute_group acs_group = { .attrs = acs_attrs };
static const struct attribute_group vl_group = { .attrs = vl_attrs };
static const struct iio_info acs_info = { .attrs = &acs_group };
static const struct iio_info vl_info = { .attrs = &vl_group };

static int lcs_probe(struct platform_device *pdev)
{
	struct iio_dev *indio_dev;
	struct lcs_state *st;
	struct resource *res;

	indio_dev = devm_iio_device_alloc(&pdev->dev, sizeof(*st));
	if (!indio_dev)
		return -ENOMEM;
	st = iio_priv(indio_dev);
	mutex_init(&st->lock);
	st->variant = (enum lcs_variant)(uintptr_t)of_device_get_match_data(&pdev->dev);

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -ENODEV;
	/* no request_mem_region: /dev/mem users must keep access */
	st->base = devm_ioremap(&pdev->dev, res->start, resource_size(res));
	if (!st->base)
		return -ENOMEM;

	indio_dev->name = "libre-clock-sync";
	indio_dev->info = st->variant == LCS_X0426 ? &acs_info : &vl_info;
	indio_dev->modes = INDIO_DIRECT_MODE;

	if (st->variant == LCS_X0426)
		dev_info(&pdev->dev, "%s [X0426]: status=%u tuning=%u\n",
			 LCS_MOD_TAG, lcs_status(st), lcs_tuning(st));
	else
		dev_info(&pdev->dev, "%s [Tezuka]: status=%u dac=%u ferr=%d ref=%s\n",
			 LCS_MOD_TAG, lcs_status(st), lcs_tuning(st),
			 (s32)rd(st, VL_FERR), vl_refsel_names[rd(st, VL_REFSEL) & 3]);

	return devm_iio_device_register(&pdev->dev, indio_dev);
}

static const struct of_device_id lcs_of_match[] = {
	{ .compatible = "ad_clock_sync", .data = (void *)LCS_X0426 },
	{ .compatible = "tezuka,antsdr", .data = (void *)LCS_TEZUKA },
	{ }
};
MODULE_DEVICE_TABLE(of, lcs_of_match);

static struct platform_driver lcs_driver = {
	.driver = {
		.name = "libre-clock-sync",
		.of_match_table = lcs_of_match,
	},
	.probe = lcs_probe,
};
module_platform_driver(lcs_driver);

MODULE_DESCRIPTION("LibreSDR VCTCXO 10 MHz/PPS discipline IIO interface");
MODULE_AUTHOR("Jose Soler (EA3HMJ)");
MODULE_VERSION(LCS_VERSION);
MODULE_LICENSE("GPL");
