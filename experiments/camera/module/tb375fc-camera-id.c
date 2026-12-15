// SPDX-License-Identifier: GPL-2.0-only
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>

static DEFINE_MUTEX(camera_lock);

static int read_sensor_id(struct i2c_adapter *adapter, u16 addr, u16 reg,
			  unsigned int count, u32 *id)
{
	u8 index[] = { reg >> 8, reg };
	u8 data[3];
	struct i2c_msg msg[] = {
		{ .addr = addr, .len = sizeof(index), .buf = index },
		{ .addr = addr, .flags = I2C_M_RD, .len = count, .buf = data },
	};
	int ret, i;

	ret = i2c_transfer(adapter, msg, ARRAY_SIZE(msg));
	if (ret != ARRAY_SIZE(msg))
		return ret < 0 ? ret : -EIO;

	*id = 0;
	for (i = 0; i < count; i++)
		*id = (*id << 8) | data[i];

	return 0;
}

static int camera_identify(struct device *dev, struct i2c_adapter *adapter)
{
	static const u16 addrs[] = { 0x36, 0x10 };
	bool rear = device_property_read_bool(dev, "lenovo,rear-camera");
	struct gpio_desc *reset, *analog, *core, *first, *second;
	struct pinctrl_state *active, *idle;
	struct regulator *dovdd, *afvdd = NULL;
	struct pinctrl *pins;
	struct clk *mclk;
	int ret, i;
	u32 id;

	reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(reset))
		return PTR_ERR(reset);
	analog = devm_gpiod_get(dev, "analog-enable", GPIOD_OUT_LOW);
	if (IS_ERR(analog))
		return PTR_ERR(analog);
	core = devm_gpiod_get(dev, "core-enable", GPIOD_OUT_LOW);
	if (IS_ERR(core))
		return PTR_ERR(core);
	dovdd = devm_regulator_get(dev, "dovdd");
	if (IS_ERR(dovdd))
		return PTR_ERR(dovdd);
	if (rear) {
		afvdd = devm_regulator_get(dev, "afvdd");
		if (IS_ERR(afvdd))
			return PTR_ERR(afvdd);
	}
	mclk = devm_clk_get(dev, "mclk");
	if (IS_ERR(mclk))
		return PTR_ERR(mclk);
	pins = devm_pinctrl_get(dev);
	if (IS_ERR(pins))
		return PTR_ERR(pins);
	active = pinctrl_lookup_state(pins, "mclk-active");
	if (IS_ERR(active))
		return PTR_ERR(active);
	idle = pinctrl_lookup_state(pins, "mclk-idle");
	if (IS_ERR(idle))
		return PTR_ERR(idle);

	if (clk_get_rate(mclk) != 24000000 ||
	    regulator_get_voltage(dovdd) != 1800000 ||
	    (afvdd && regulator_get_voltage(afvdd) != 2800000))
		return dev_err_probe(dev, -ERANGE, "unexpected MCLK or supply setting\n");

	first = rear ? analog : core;
	second = rear ? core : analog;

	msleep(1);
	ret = clk_prepare_enable(mclk);
	if (ret)
		return ret;
	ret = pinctrl_select_state(pins, active);
	if (ret)
		goto stop_clock;
	msleep(rear ? 1 : 2);

	ret = regulator_enable(dovdd);
	if (ret)
		goto idle_clock;
	msleep(rear ? 1 : 5);
	gpiod_set_value_cansleep(first, 1);
	msleep(rear ? 1 : 9);
	gpiod_set_value_cansleep(second, 1);
	msleep(5);
	if (afvdd) {
		ret = regulator_enable(afvdd);
		if (ret)
			goto disable_gpio_rails;
		msleep(3);
	}
	gpiod_set_value_cansleep(reset, 0);
	msleep(5);

	dev_info(dev, "%s active: MCLK=%lu Hz DOVDD=%d uV AFVDD=%d uV\n",
		 rear ? "OV13B10" : "SC820CS", clk_get_rate(mclk),
		 regulator_get_voltage(dovdd),
		 afvdd ? regulator_get_voltage(afvdd) : 0);

	ret = -ENODEV;
	for (i = 0; i < ARRAY_SIZE(addrs); i++) {
		int err;

		err = read_sensor_id(adapter, addrs[i], rear ? 0x300a : 0x3107,
				     rear ? 3 : 2, &id);
		if (err) {
			dev_info(dev, "I2C 0x%02x read failed: %d\n", addrs[i], err);
			continue;
		}
		dev_info(dev, "I2C 0x%02x chip ID 0x%06x\n", addrs[i], id);
		if (id == (rear ? 0x560d42 : 0xd154)) {
			ret = 0;
			break;
		}
	}

	gpiod_set_value_cansleep(reset, 1);
	if (afvdd && regulator_disable(afvdd))
		dev_err(dev, "could not disable AFVDD\n");
disable_gpio_rails:
	gpiod_set_value_cansleep(second, 0);
	gpiod_set_value_cansleep(first, 0);
	if (regulator_disable(dovdd))
		dev_err(dev, "could not disable DOVDD\n");
idle_clock:
	if (pinctrl_select_state(pins, idle))
		dev_err(dev, "could not restore MCLK pin to idle\n");
stop_clock:
	clk_disable_unprepare(mclk);

	return ret;
}

static int camera_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *bus;
	struct i2c_adapter *adapter;
	void *group;
	int ret;

	bus = of_parse_phandle(dev->of_node, "i2c-bus", 0);
	if (!bus)
		return -EINVAL;
	adapter = of_find_i2c_adapter_by_node(bus);
	of_node_put(bus);
	if (!adapter)
		return -EPROBE_DEFER;

	mutex_lock(&camera_lock);
	group = devres_open_group(dev, NULL, GFP_KERNEL);
	if (group) {
		ret = camera_identify(dev, adapter);
		devres_release_group(dev, group);
	} else {
		ret = -ENOMEM;
	}
	mutex_unlock(&camera_lock);
	i2c_put_adapter(adapter);

	return ret;
}

static const struct of_device_id camera_matches[] = {
	{ .compatible = "lenovo,tb375fc-camera-id" },
	{ }
};

/* No MODULE_DEVICE_TABLE: load explicitly to run the one-shot test. */
static struct platform_driver camera_driver = {
	.probe = camera_probe,
	.driver = {
		.name = "tb375fc-camera-id",
		.of_match_table = camera_matches,
	},
};
module_platform_driver(camera_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("TB375FC one-shot camera power and I2C identification");
