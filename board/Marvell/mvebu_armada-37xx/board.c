/*
 * Copyright (C) 2016 Stefan Roese <sr@denx.de>
 *
 * SPDX-License-Identifier:	GPL-2.0+
 */

#include <common.h>
#include <dm.h>
#include <i2c.h>
#include <phy.h>
#include <miiphy.h>
#include <asm/io.h>
#include <asm/gpio.h>
#include <asm/arch/cpu.h>
#include <asm/arch/soc.h>
#include <power/regulator.h>
#ifdef CONFIG_BOARD_CONFIG_EEPROM
#include <mvebu/cfg_eeprom.h>
#endif

DECLARE_GLOBAL_DATA_PTR;

/* on Armada3700 rev2 devel-board, IO expander (with I2C address 0x22) bit
 * 14 is used as Serdes Lane 2 muxing, which could be used as SATA PHY or
 * USB3 PHY.
 */
enum COMPHY_LANE2_MUXING {
	COMPHY_LANE2_MUX_USB3,
	COMPHY_LANE2_MUX_SATA
};

/* IO expander I2C device */
#define I2C_IO_EXP_ADDR		0x22
#define I2C_IO_CFG_REG_0	0x6
#define I2C_IO_DATA_OUT_REG_0	0x2
#define I2C_IO_REG_0_SATA_OFF	2
#define I2C_IO_REG_0_USB_H_OFF	1
#define I2C_IO_COMPHY_SATA3_USB_MUX_BIT	14

/* The pin control values are the same for DB and Espressobin */
#define PINCTRL_NB_REG_VALUE	0x000173fa
#define PINCTRL_SB_REG_VALUE	0x00007a23

/* Ethernet switch registers */
/* SMI addresses for multi-chip mode */
#define MVEBU_PORT_CTRL_SMI_ADDR(p)	(16 + (p))
#define MVEBU_SW_G1_SMI_ADDR		(27)
#define MVEBU_SW_G2_SMI_ADDR		(28)

/* Multi-chip mode */
#define MVEBU_SW_SMI_DATA_REG		(1)
#define MVEBU_SW_SMI_CMD_REG		(0)
 #define SW_SMI_CMD_REG_ADDR_OFF	0
 #define SW_SMI_CMD_DEV_ADDR_OFF	5
 #define SW_SMI_CMD_SMI_OP_OFF		10
 #define SW_SMI_CMD_SMI_MODE_OFF	12
 #define SW_SMI_CMD_SMI_BUSY_OFF	15

/* Single-chip mode */
/* Switch Port Registers */
#define MVEBU_SW_LINK_CTRL_REG		(1)
#define MVEBU_SW_PORT_CTRL_REG		(4)

/* Global 2 Registers */
#define MVEBU_G2_SMI_PHY_CMD_REG	(24)
#define MVEBU_G2_SMI_PHY_DATA_REG	(25)

/* Marvell 88E1512 */
#define MII_MARVELL_PHY_PAGE		22

#define MV88E1512_GENERAL_CTRL		20
#define MV88E1512_MODE_SGMII		1
#define MV88E1512_RESET_OFFS		15

#define CCPE_MV88E1512_PHYADDR		0x1
#define CCPE_MV88E6341_ADDR			0x3

/*
* For Armada3700 A0 chip, comphy serdes lane 2 could be used as PHY for SATA
* or USB3.
* For Armada3700 rev2 devel-board, pin 14 of IO expander PCA9555 with I2C
* address 0x22 is used as Serdes Lane 2 muxing; the pin needs to be set in
* output mode: high level is for SATA while low level is for USB3;
*/
static int board_comphy_usb3_sata_mux(enum COMPHY_LANE2_MUXING comphy_mux)
{
	int ret;
	u8 buf[8];
	struct udevice *i2c_dev;
	int i2c_byte, i2c_bit_in_byte;

	if (!of_machine_is_compatible("marvell,armada-3720-db-v2") &&
	    !of_machine_is_compatible("marvell,armada-3720-db-v3"))
		return 0;

	ret = i2c_get_chip_for_busnum(0, I2C_IO_EXP_ADDR, 1, &i2c_dev);
	if (ret) {
		printf("Cannot find PCA9555: %d\n", ret);
		return 0;
	}

	ret = dm_i2c_read(i2c_dev, I2C_IO_CFG_REG_0, buf, 2);
	if (ret) {
		printf("Failed to read IO expander value via I2C\n");
		return ret;
	}

	i2c_byte = I2C_IO_COMPHY_SATA3_USB_MUX_BIT / 8;
	i2c_bit_in_byte = I2C_IO_COMPHY_SATA3_USB_MUX_BIT % 8;

	/* Configure IO exander bit 14 of address 0x22 in output mode */
	buf[i2c_byte] &= ~(1 << i2c_bit_in_byte);
	ret = dm_i2c_write(i2c_dev, I2C_IO_CFG_REG_0, buf, 2);
	if (ret) {
		printf("Failed to set IO expander via I2C\n");
		return ret;
	}

	ret = dm_i2c_read(i2c_dev, I2C_IO_DATA_OUT_REG_0, buf, 2);
	if (ret) {
		printf("Failed to read IO expander value via I2C\n");
		return ret;
	}

	/* Configure output level for IO exander bit 14 of address 0x22 */
	if (comphy_mux == COMPHY_LANE2_MUX_SATA)
		buf[i2c_byte] |= (1 << i2c_bit_in_byte);
	else
		buf[i2c_byte] &= ~(1 << i2c_bit_in_byte);

	ret = dm_i2c_write(i2c_dev, I2C_IO_DATA_OUT_REG_0, buf, 2);
	if (ret) {
		printf("Failed to set IO expander via I2C\n");
		return ret;
	}

	return 0;
}

int board_early_init_f(void)
{
	return 0;
}

int gpio_reset_n(char *name, char *alias, int delay)
{
#ifdef CONFIG_DM_GPIO
	struct gpio_desc desc;
	int ret;

	ret = dm_gpio_lookup_name(name, &desc);
	if (ret)
		return ret;

	ret = dm_gpio_request(&desc, alias);
	if (ret)
		return ret;
	dm_gpio_set_dir_flags(&desc, GPIOD_IS_OUT);
	dm_gpio_set_value(&desc, 0);
	udelay(delay);
	dm_gpio_set_value(&desc, 1);

#endif /* CONFIG_DM_GPIO */
	return 0;
}

int board_init(void)
{
	/* adress of boot parameters */
	gd->bd->bi_boot_params = CONFIG_SYS_SDRAM_BASE + 0x100;

#ifdef CONFIG_BOARD_CONFIG_EEPROM
	cfg_eeprom_init();
#endif
	/* enable serdes lane 2 mux for sata phy */
	board_comphy_usb3_sata_mux(COMPHY_LANE2_MUX_SATA);

	if (of_machine_is_compatible("gti,armada-3720-ccpe-r0")) {
		/* reset wifi chip */
		gpio_reset_n("GPIO14", "WIFI_PWR_Dn", 5000);
		gpio_reset_n("GPIO12", "EXTPHY_RSTn", 20000);
	}
	return 0;
}

/* Board specific AHCI / SATA enable code */
int board_ahci_enable(void)
{
	struct udevice *dev;
	int ret;
	u8 buf[8];

	/* Only DB requres this configuration */
	if (!of_machine_is_compatible("marvell,armada-3720-db"))
		return 0;

	/* Configure IO exander PCA9555: 7bit address 0x22 */
	ret = i2c_get_chip_for_busnum(0, I2C_IO_EXP_ADDR, 1, &dev);
	if (ret) {
		printf("Cannot find PCA9555: %d\n", ret);
		return 0;
	}

	ret = dm_i2c_read(dev, I2C_IO_CFG_REG_0, buf, 1);
	if (ret) {
		printf("Failed to read IO expander value via I2C\n");
		return -EIO;
	}

	/*
	 * Enable SATA power via IO expander connected via I2C by setting
	 * the corresponding bit to output mode to enable power for SATA
	 */
	buf[0] &= ~(1 << I2C_IO_REG_0_SATA_OFF);
	ret = dm_i2c_write(dev, I2C_IO_CFG_REG_0, buf, 1);
	if (ret) {
		printf("Failed to set IO expander via I2C\n");
		return -EIO;
	}

	return 0;
}

/* Board specific xHCI enable code */
int board_xhci_enable(fdt_addr_t base)
{
	struct udevice *dev;
	int ret;
	u8 buf[8];

	/* Only DB requres this configuration */
	if (!of_machine_is_compatible("marvell,armada-3720-db"))
		return 0;

	/* Configure IO exander PCA9555: 7bit address 0x22 */
	ret = i2c_get_chip_for_busnum(0, I2C_IO_EXP_ADDR, 1, &dev);
	if (ret) {
		printf("Cannot find PCA9555: %d\n", ret);
		return 0;
	}

	printf("Enable USB VBUS\n");

	/*
	 * Read configuration (direction) and set VBUS pin as output
	 * (reset pin = output)
	 */
	ret = dm_i2c_read(dev, I2C_IO_CFG_REG_0, buf, 1);
	if (ret) {
		printf("Failed to read IO expander value via I2C\n");
		return -EIO;
	}
	buf[0] &= ~(1 << I2C_IO_REG_0_USB_H_OFF);
	ret = dm_i2c_write(dev, I2C_IO_CFG_REG_0, buf, 1);
	if (ret) {
		printf("Failed to set IO expander via I2C\n");
		return -EIO;
	}

	/* Read VBUS output value and disable it */
	ret = dm_i2c_read(dev, I2C_IO_DATA_OUT_REG_0, buf, 1);
	if (ret) {
		printf("Failed to read IO expander value via I2C\n");
		return -EIO;
	}
	buf[0] &= ~(1 << I2C_IO_REG_0_USB_H_OFF);
	ret = dm_i2c_write(dev, I2C_IO_DATA_OUT_REG_0, buf, 1);
	if (ret) {
		printf("Failed to set IO expander via I2C\n");
		return -EIO;
	}

	/*
	 * Required delay for configuration to settle - must wait for
	 * power on port is disabled in case VBUS signal was high,
	 * required 3 seconds delay to let VBUS signal fully settle down
	 */
	mdelay(3000);

	/* Enable VBUS power: Set output value of VBUS pin as enabled */
	buf[0] |= (1 << I2C_IO_REG_0_USB_H_OFF);
	ret = dm_i2c_write(dev, I2C_IO_DATA_OUT_REG_0, buf, 1);
	if (ret) {
		printf("Failed to set IO expander via I2C\n");
		return -EIO;
	}

	mdelay(500); /* required delay to let output value settle */

	return 0;
}

/* Helper function for accessing switch devices in multi-chip connection mode */
static int mii_multi_chip_mode_write(struct mii_dev *bus, int dev_smi_addr,
				     int smi_addr, int reg, u16 value)
{
	u16 smi_cmd = 0;

	if (bus->write(bus, dev_smi_addr, 0,
		       MVEBU_SW_SMI_DATA_REG, value) != 0) {
		printf("Error writing to the PHY addr=%02x reg=%02x\n",
		       smi_addr, reg);
		return -EFAULT;
	}

	smi_cmd = (1 << SW_SMI_CMD_SMI_BUSY_OFF) |
		  (1 << SW_SMI_CMD_SMI_MODE_OFF) |
		  (1 << SW_SMI_CMD_SMI_OP_OFF) |
		  (smi_addr << SW_SMI_CMD_DEV_ADDR_OFF) |
		  (reg << SW_SMI_CMD_REG_ADDR_OFF);
	if (bus->write(bus, dev_smi_addr, 0,
		       MVEBU_SW_SMI_CMD_REG, smi_cmd) != 0) {
		printf("Error writing to the PHY addr=%02x reg=%02x\n",
		       smi_addr, reg);
		return -EFAULT;
	}

	return 0;
}

int board_network_enable_espressobin(struct mii_dev *bus)
{
	/*
	 * FIXME: remove this code once Topaz driver gets available
	 * A3720 Community Board Only
	 * Configure Topaz switch (88E6341)
	 * Set port 0,1,2,3 to forwarding Mode (through Switch Port registers)
	 */
	mii_multi_chip_mode_write(bus, 1, MVEBU_PORT_CTRL_SMI_ADDR(0),
				  MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 1, MVEBU_PORT_CTRL_SMI_ADDR(1),
				  MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 1, MVEBU_PORT_CTRL_SMI_ADDR(2),
				  MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 1, MVEBU_PORT_CTRL_SMI_ADDR(3),
				  MVEBU_SW_PORT_CTRL_REG, 0x7f);

	/* RGMII Delay on Port 0 (CPU port), force link to 1000Mbps */
	mii_multi_chip_mode_write(bus, 1, MVEBU_PORT_CTRL_SMI_ADDR(0),
				  MVEBU_SW_LINK_CTRL_REG, 0xe002);

	/* Power up PHY 1, 2, 3 (through Global 2 registers) */
	mii_multi_chip_mode_write(bus, 1, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_DATA_REG, 0x1140);
	mii_multi_chip_mode_write(bus, 1, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x9620);
	mii_multi_chip_mode_write(bus, 1, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x9640);
	mii_multi_chip_mode_write(bus, 1, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x9660);

	return 0;
}

int board_network_enable_espressobin_v8(struct mii_dev *bus)
{
	/*
	 * FIXME: remove this code once 88e6361 driver gets available
	 * A3720 Community Board v8 Only
	 * Configure 88E6361
	 * Set port 0,3,4,5 to forwarding Mode (through Switch Port registers)
	 */
	mii_multi_chip_mode_write(bus, 6, 0, MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 6, 3, MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 6, 4, MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 6, 5, MVEBU_SW_PORT_CTRL_REG, 0x7f);

	/* RGMII Delay on Port 0 (CPU port), force link to 1000Mbps */
	mii_multi_chip_mode_write(bus, 6, 0, MVEBU_SW_LINK_CTRL_REG, 0xe002);

	/* Power up PHY 3, 4, 5 (through Global 2 registers) */
	mii_multi_chip_mode_write(bus, 6, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_DATA_REG, 0x1140);
	mii_multi_chip_mode_write(bus, 6, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x9460);
	mii_multi_chip_mode_write(bus, 6, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x9480);
	mii_multi_chip_mode_write(bus, 6, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x94A0);

	return 0;
}

void force_phy_88e1512_sgmii_to_copper(u16 devaddr)
{
	const char *name;
	u16 reg;

	name = miiphy_get_current_dev();
	if (name) {
		/* SGMII-to-Copper mode initialization */

		/* Select page 18 */
		miiphy_write(name, devaddr, MII_MARVELL_PHY_PAGE, 0x12);
		/* In reg 20, write MODE[2:0] = 0x1 (SGMII to Copper) */
		miiphy_read(name, devaddr, MV88E1512_GENERAL_CTRL, &reg);
		reg &= ~0x7;
		reg |= MV88E1512_MODE_SGMII;
		miiphy_write(name, devaddr, MV88E1512_GENERAL_CTRL, reg);
		/* PHY reset is necessary after changing MODE[2:0] */
		miiphy_read(name, devaddr, MV88E1512_GENERAL_CTRL, &reg);
		reg |= 1 << MV88E1512_RESET_OFFS;
		miiphy_write(name, devaddr, MV88E1512_GENERAL_CTRL, reg);
		/* Reset page selection */
		miiphy_write(name, devaddr, MII_MARVELL_PHY_PAGE, 0);
		udelay(100);

		/* Enable and Restart Autonegotiation */
		miiphy_read(name, devaddr, MII_BMCR, &reg);
		reg &= ~(BMCR_PDOWN | BMCR_ISOLATE);
		reg |= BMCR_ANENABLE | BMCR_ANRESTART;
		miiphy_write(name, devaddr, MII_BMCR, reg);
	}
}

int board_network_enable_ccpe(struct mii_dev *bus)
{
	// Force SGMII CMODE mode for Port#5
	mii_multi_chip_mode_write(bus, CCPE_MV88E6341_ADDR,
		MVEBU_PORT_CTRL_SMI_ADDR(5), 0x1A, 0xA100);
	mii_multi_chip_mode_write(bus, CCPE_MV88E6341_ADDR,
		MVEBU_PORT_CTRL_SMI_ADDR(4), 0x1A, 0xDEA0);
	mii_multi_chip_mode_write(bus, CCPE_MV88E6341_ADDR,
		MVEBU_PORT_CTRL_SMI_ADDR(5), 0x0, 0xA);
	mii_multi_chip_mode_write(bus, CCPE_MV88E6341_ADDR,
		MVEBU_PORT_CTRL_SMI_ADDR(5), 0x1A, 0x0A02);
	mii_multi_chip_mode_write(bus, CCPE_MV88E6341_ADDR,
		MVEBU_PORT_CTRL_SMI_ADDR(4), 0x1A, 0xDEA2);

	// Restart SERDES AN
	mii_multi_chip_mode_write(bus, CCPE_MV88E6341_ADDR,
		MVEBU_SW_G2_SMI_ADDR, MVEBU_G2_SMI_PHY_DATA_REG, 0x2000);
	mii_multi_chip_mode_write(bus, CCPE_MV88E6341_ADDR,
		MVEBU_SW_G2_SMI_ADDR, MVEBU_G2_SMI_PHY_CMD_REG, 0x82A4);
	mii_multi_chip_mode_write(bus, CCPE_MV88E6341_ADDR,
		MVEBU_SW_G2_SMI_ADDR, MVEBU_G2_SMI_PHY_DATA_REG, 0x1340);
	mii_multi_chip_mode_write(bus, CCPE_MV88E6341_ADDR,
		MVEBU_SW_G2_SMI_ADDR, MVEBU_G2_SMI_PHY_CMD_REG, 0x86A4);

	mii_multi_chip_mode_write(bus, CCPE_MV88E6341_ADDR,
		MVEBU_PORT_CTRL_SMI_ADDR(5), MVEBU_SW_LINK_CTRL_REG, 0x3);

	/* setup 88e1512 SGMII-to-Copper mode */
	force_phy_88e1512_sgmii_to_copper(CCPE_MV88E1512_PHYADDR);

	return 0;
}

int board_network_enable_axc300(struct mii_dev *bus)
{
	int i;

	/*
	 * FIXME: remove this code once Topaz driver gets available
	 * A3720 axc300 Board Only
	 * Configure Topaz switch (88E6341)
	 * Set port 0,1,2,3,4 to forwarding Mode (through Switch Port registers)
	 */
	for (i = 0; i <= 5; i++) {
		mii_multi_chip_mode_write(bus,3, MVEBU_PORT_CTRL_SMI_ADDR(i),
					  MVEBU_SW_PORT_CTRL_REG, 0x7f);
	}

	/* Port 5 (CPU port), force link to 1000Mbps */
	mii_multi_chip_mode_write(bus, 3, MVEBU_PORT_CTRL_SMI_ADDR(5),
				  MVEBU_SW_LINK_CTRL_REG, 0x2002);

	/* Power up PHY 0, 1, 2, 3, 4 (through Global 2 registers) */
	mii_multi_chip_mode_write(bus, 3, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_DATA_REG, 0x1140);
	for (i = 0; i < 5; i++) {
		mii_multi_chip_mode_write(bus, 3, MVEBU_SW_G2_SMI_ADDR,
					  MVEBU_G2_SMI_PHY_CMD_REG, 0x9400 +
					  (MVEBU_PORT_CTRL_SMI_ADDR(i) << 5));
	}

	/* Map switch port to external phy address */
	mii_multi_chip_mode_write(bus, 3, MVEBU_SW_G2_SMI_ADDR,
							  MVEBU_G2_SMI_PHY_DATA_REG, 0);
	mii_multi_chip_mode_write(bus, 3, MVEBU_SW_G2_SMI_ADDR,
							  MVEBU_G2_SMI_PHY_CMD_REG, 0xC400 | 0x10);
	/* Reset PPU */
	mii_multi_chip_mode_write(bus, 3, MVEBU_SW_G1_SMI_ADDR, 0x04, 0x1);
	mii_multi_chip_mode_write(bus, 3, MVEBU_PORT_CTRL_SMI_ADDR(5),
							  0x1A, 0xA42E);
	mii_multi_chip_mode_write(bus, 3, MVEBU_PORT_CTRL_SMI_ADDR(4),
							  0x1A, 0xC1E6);
	mii_multi_chip_mode_write(bus, 3, MVEBU_SW_G1_SMI_ADDR,
							  0x04, 0x4001);

	return 0;
}

int board_network_enable_espressobin_ultra_v2(struct mii_dev *bus)
{
	/*
	 * FIXME: remove this code once 88e6361 driver gets available
	 * A3720 ESPRESSObin Ultra Board v2 Only
	 * Configure 88E6361
	 * Set port 0,3,4,5,6,7 to forwarding Mode (through Switch Port registers)
	 */
	mii_multi_chip_mode_write(bus, 6, 0, MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 6, 3, MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 6, 4, MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 6, 5, MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 6, 6, MVEBU_SW_PORT_CTRL_REG, 0x7f);
	mii_multi_chip_mode_write(bus, 6, 7, MVEBU_SW_PORT_CTRL_REG, 0x7f);

	/* Port 0 (CPU port), force link to 1000Mbps */
	mii_multi_chip_mode_write(bus, 6, 0, MVEBU_SW_LINK_CTRL_REG, 0x0002);

	/* Power up PHY 3, 4, 5, 6, 7 (through Global 2 registers) */
	mii_multi_chip_mode_write(bus, 6, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_DATA_REG, 0x1140);
	mii_multi_chip_mode_write(bus, 6, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x9460);
	mii_multi_chip_mode_write(bus, 6, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x9480);
	mii_multi_chip_mode_write(bus, 6, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x94A0);
	mii_multi_chip_mode_write(bus, 6, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x94C0);
	mii_multi_chip_mode_write(bus, 6, MVEBU_SW_G2_SMI_ADDR,
				  MVEBU_G2_SMI_PHY_CMD_REG, 0x94E0);

	return 0;
}

/* Bring-up board-specific network stuff */
int board_network_enable(struct mii_dev *bus)
{
	if (of_machine_is_compatible("marvell,armada-3720-espressobin-v8")) {
		return board_network_enable_espressobin_v8(bus);
	}

	if (of_machine_is_compatible("marvell,armada-3720-espressobin")) {
		return board_network_enable_espressobin(bus);
	}

	if (of_machine_is_compatible("gti,armada-3720-ccpe-r0")) {
		return board_network_enable_ccpe(bus);
	}

	if (of_machine_is_compatible("gti,armada-3720-espressobin-ultra-r2")) {
		return board_network_enable_espressobin_ultra_v2(bus);
	}

	if (of_machine_is_compatible("gti,armada-3720-axc300-v3")) {
		return board_network_enable_axc300(bus);
	}
	return 0;
}
