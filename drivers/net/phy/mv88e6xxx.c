/*
 * Copyright (C) 2018 Marvell International Ltd.
 *
 * SPDX-License-Identifier:	GPL-2.0
 * https://spdx.org/licenses
 */

#include "mv88e6xxx.h"
/* If the switch's ADDR[4:0] strap pins are strapped to zero, it will
 * use all 32 SMI bus addresses on its SMI bus, and all switch registers
 * will be directly accessible on some {device address,register address}
 * pair.  If the ADDR[4:0] pins are not strapped to zero, the switch
 * will only respond to SMI transactions to that specific address, and
 * an indirect addressing mechanism needs to be used to access its
 * registers.
 */

static struct mv88e6xxx_dev soho_dev;
static struct mv88e6xxx_dev *soho_dev_handle;
static int REG_PORT_BASE = REG_PORT_BASE_UNDEFINED;

static int mv88e6xxx_reg_wait_ready(struct mv88e6xxx_dev *dev)
{
	int ret;
	int i;
	int loop_timeout = 16;
	unsigned short val;
	const char *name = miiphy_get_current_dev();

	if (!name)
		return -ENXIO;

	for (i = 0; i < loop_timeout; i++) {
		ret = miiphy_read(name, dev->phy_addr, SMI_CMD, &val);
		if (ret < 0)
			return ret;
		if ((val & SMI_CMD_BUSY) == 0)
			return 0;
	}

	return -ETIMEDOUT;
}

int mv88e6xxx_read_register(struct mv88e6xxx_dev *dev, int port, int reg)
{
	int ret;
	unsigned short val;
	const char *name = miiphy_get_current_dev();

	if (!name)
		return -ENXIO;

	if (!dev)
		return -ENODEV;

	if (dev->addr_mode == 0) {
		ret = miiphy_read(name, port, reg, &val);
		if (ret < 0)
			return ret;
		else
			return (int)val;
	}

	/* Wait for the bus to become free. */
	ret = mv88e6xxx_reg_wait_ready(dev);
	if (ret < 0)
		return ret;

	/* Transmit the read command. */
	ret = miiphy_write(
		name, dev->phy_addr, SMI_CMD,
		SMI_CMD_OP_22_READ |
		((port & SMI_CMD_DEV_ADDR_MASK) << SMI_CMD_DEV_ADDR_SIZE) |
		(reg & SMI_CMD_REG_ADDR_MASK));
	if (ret < 0)
		return ret;

	/* Wait for the read command to complete. */
	ret = mv88e6xxx_reg_wait_ready(dev);
	if (ret < 0)
		return ret;

	/* Read the data. */
	ret = miiphy_read(name, dev->phy_addr, SMI_DATA, &val);
	if (ret < 0)
		return ret;

	return (int)val;
}

int mv88e6xxx_write_register(struct mv88e6xxx_dev *dev, int port, int reg,
			     unsigned short val)
{
	int ret;
	const char *name = miiphy_get_current_dev();

	if (!name)
		return -ENXIO;

	if (!dev)
		return -ENODEV;

	if (dev->addr_mode == 0)
		return miiphy_write(name, port, reg, val);

	/* Wait for the bus to become free. */
	ret = mv88e6xxx_reg_wait_ready(dev);
	if (ret < 0)
		return ret;

	/* Transmit data to write. */
	ret = miiphy_write(name, dev->phy_addr, SMI_DATA, val);
	if (ret < 0)
		return ret;

	/* Transmit the write command. */
	ret = miiphy_write(
		name, dev->phy_addr, SMI_CMD,
		SMI_CMD_OP_22_WRITE |
		((port & SMI_CMD_DEV_ADDR_MASK) << SMI_CMD_DEV_ADDR_SIZE) |
		(reg & SMI_CMD_REG_ADDR_MASK));
	if (ret < 0)
		return ret;

	/* Wait for the read command to complete. */
	ret = mv88e6xxx_reg_wait_ready(dev);
	if (ret < 0)
		return ret;

	return 0;
}

static int mv88e6xxx_reg_wait_ready_indirect(struct mv88e6xxx_dev *dev)
{
	int ret, i;
	int loop_timeout = 16;

	for (i = 0; i < loop_timeout; i++) {
		ret = mv88e6xxx_read_register(dev, REG_GLOBAL2, GLOBAL2_SMI_OP);
		if (ret < 0)
			return ret;
		if (!(ret & GLOBAL2_SMI_OP_BUSY))
			return 0;
	}
	return -ETIMEDOUT;
}

static int mv88e6xxx_read_indirect(struct mv88e6xxx_dev *dev, int port, int reg)
{
	int ret;

	ret = mv88e6xxx_write_register(
		dev, REG_GLOBAL2, GLOBAL2_SMI_OP,
		GLOBAL2_SMI_OP_22_READ |
		((port & SMI_CMD_DEV_ADDR_MASK) << SMI_CMD_DEV_ADDR_SIZE) |
		(reg & SMI_CMD_REG_ADDR_MASK));
	if (ret < 0)
		return ret;

	ret = mv88e6xxx_reg_wait_ready_indirect(dev);
	if (ret < 0)
		return ret;

	ret = mv88e6xxx_read_register(dev, REG_GLOBAL2, GLOBAL2_SMI_DATA);

	return ret;
}

static int mv88e6xxx_write_indirect(struct mv88e6xxx_dev *dev, int port,
				    int reg, unsigned short val)
{
	int ret;

	ret = mv88e6xxx_write_register(dev, REG_GLOBAL2, GLOBAL2_SMI_DATA, val);
	if (ret < 0)
		return ret;

	ret = mv88e6xxx_write_register(
		dev, REG_GLOBAL2, GLOBAL2_SMI_OP,
		GLOBAL2_SMI_OP_22_WRITE |
		((port & SMI_CMD_DEV_ADDR_MASK) << SMI_CMD_DEV_ADDR_SIZE) |
		(reg & SMI_CMD_REG_ADDR_MASK));

	return mv88e6xxx_reg_wait_ready_indirect(dev);
}

int mv88e6xxx_read_phy_register(struct mv88e6xxx_dev *dev, int port, int page,
				int reg)
{
	int ret;

	if (!dev)
		return -ENODEV;

	ret = mv88e6xxx_write_indirect(dev, port, SMI_PHY_PAGE_REG, page);
	if (ret < 0)
		goto restore_page_0;

	ret = mv88e6xxx_read_indirect(dev, port, reg);

restore_page_0:
	mv88e6xxx_write_indirect(dev, port, SMI_PHY_PAGE_REG, 0x0);

	return ret;
}

int mv88e6xxx_write_phy_register(struct mv88e6xxx_dev *dev, int port, int page,
				 int reg, unsigned short val)
{
	int ret;

	if (!dev) {
		printf("Soho dev not initialized\n");
		return -1;
	}

	ret = mv88e6xxx_write_indirect(dev, port, SMI_PHY_PAGE_REG, page);
	if (ret < 0)
		goto restore_page_0;

	ret = mv88e6xxx_write_indirect(dev, port, reg, val);

restore_page_0:
	mv88e6xxx_write_indirect(dev, port, SMI_PHY_PAGE_REG, 0x0);

	return ret;
}

void mv88e6xxx_display_switch_info(struct mv88e6xxx_dev *dev)
{
	unsigned int product_num;

	if (dev->id < 0) {
		printf("No Switch Device Found\n");
		return;
	}

	product_num = ((unsigned int)dev->id) >> 4;
	if (product_num == PORT_SWITCH_ID_PROD_NUM_6390 ||
	    product_num == PORT_SWITCH_ID_PROD_NUM_6390X ||
	    product_num == PORT_SWITCH_ID_PROD_NUM_6290 ||
	    product_num == PORT_SWITCH_ID_PROD_NUM_6190) {
		printf("Switch    : SOHO\n");
		printf("Series    : Peridot\n");
		printf("Product # : %X\n", product_num);
		printf("Revision  : %X\n", dev->id & 0xf);
		if (dev->cpu_port != -1)
			printf("Cpu port  : %d\n", dev->cpu_port);
	} else if (product_num == PORT_SWITCH_ID_PROD_NUM_6361) {
		printf("Switch    : SOHO\n");
		printf("Series    : Amethyst\n");
		printf("Product # : %X\n", product_num);
		printf("Revision  : %X\n", dev->id & 0xf);
		if (dev->cpu_port != -1)
			printf("Cpu port  : %d\n", dev->cpu_port);
	} else if (product_num == PORT_SWITCH_ID_PROD_NUM_6141 ||
		   product_num == PORT_SWITCH_ID_PROD_NUM_6341) {
		printf("Switch    : SOHO\n");
		printf("Series    : Topaz\n");
		printf("Product # : %X\n", product_num);
		printf("Revision  : %X\n", dev->id & 0xf);
		if (dev->cpu_port != -1)
			printf("Cpu port  : %d\n", dev->cpu_port);
	} else {
		printf("Unknown switch with Device ID: 0x%X\n", dev->id);
	}
}

/* We expect the switch to perform auto negotiation if there is a real phy. */
int mv88e6xxx_get_link_status(struct mv88e6xxx_dev *dev, int port)
{
	int ret;

	ret = mv88e6xxx_read_register(dev, REG_PORT(port), PORT_STATUS);
	if (ret < 0)
		return ret;

	printf("Port: 0x%X, ", port);
	if (ret & PORT_STATUS_LINK) {
		printf("Link: UP, ");
	} else {
		printf("Link: Down\n");
		return 0;
	}

	if (ret & PORT_STATUS_DUPLEX)
		printf("Duplex: FULL, ");
	else
		printf("Duplex: HALF, ");

	if ((ret & PORT_STATUS_SPEED_MASK) == PORT_STATUS_SPEED_10)
		printf("Speed: 10 Mbps\n");
	else if ((ret & PORT_STATUS_SPEED_MASK) == PORT_STATUS_SPEED_100)
		printf("Speed: 100 Mbps\n");
	else if ((ret & PORT_STATUS_SPEED_MASK) == PORT_STATUS_SPEED_1000)
		printf("Speed: 1000 Mbps\n");
	else if ((ret & PORT_STATUS_SPEED_MASK) == PORT_STATUS_SPEED_2500_10G)
		printf("Speed: 10 Gb or 2500 Mbps\n");
	else
		printf("Speed: Unknown\n");

	return 0;
}

int mv88e6xxx_get_switch_id(struct mv88e6xxx_dev *dev)
{
	int id, product_num;

	/* Peridot switch port device address starts from 0
	 * Legacy switch port device address starts from 0x10
	 *
	 * In order to determine which switch is used, we need to
	 * read the ID, but inorder to read the ID, we need to know
	 * the port device address - classic chicken or the egg case.
	 *
	 * Let's read with both port device addresses, if we get 0xFFFF,
	 * the address is incorrect and we need to ready with the second
	 * address.
	 */
	id = mv88e6xxx_read_register(dev, REG_PORT_BASE_LEGACY, PORT_SWITCH_ID);
	if (((id >> 4) == 0xFFF) || ((id >> 4) == 0) ) {
		id = mv88e6xxx_read_register(dev, REG_PORT_BASE_PERIDOT,
					     PORT_SWITCH_ID);
	}

	if (id < 0)
		return id;

	product_num = id >> 4;
	if ((product_num == PORT_SWITCH_ID_PROD_NUM_6190) ||
	    (product_num == PORT_SWITCH_ID_PROD_NUM_6290) ||
	    (product_num == PORT_SWITCH_ID_PROD_NUM_6390) ||
	    (product_num == PORT_SWITCH_ID_PROD_NUM_6390X) ||
	    (product_num == PORT_SWITCH_ID_PROD_NUM_6361)) {
		/* Peridot switch port device address starts from 0 */
		REG_PORT_BASE = REG_PORT_BASE_PERIDOT;
		return id;
	} else if (product_num == PORT_SWITCH_ID_PROD_NUM_6141 ||
		   product_num == PORT_SWITCH_ID_PROD_NUM_6341) {
		/* Legacy switch port device address starts from 0x10 */
		REG_PORT_BASE = REG_PORT_BASE_LEGACY;
		return id;
	} else {
		return -ENODEV;
	}

	return 0;
}

int mv88e6xxx_initialize(const void *blob)
{
	int node = 0;
	int ret;
	int port;
	int parent = 0;
	const char *name;

	soho_dev_handle = NULL;

	/* Read Device Tree */
	node = fdt_node_offset_by_compatible(blob, -1, "marvell,mv88e6xxx");

	if (node == -FDT_ERR_NOTFOUND)
		return -ENXIO;

	/* Check whether switch node is enabled */
	ret = fdtdec_get_is_enabled(blob, node);
	if (ret == 0)
		return -EACCES;

	/* Get correct mdio-bus */
	parent = fdt_parent_offset(blob, node);
	name = fdt_getprop(blob, parent, "mdio-name", NULL);
	if (name) {
		miiphy_set_current_dev(name);
	}

	/* Initizalize Switch Device Structure */
	soho_dev.phy_addr = fdtdec_get_uint(blob, node, "phy-addr", 0);
	soho_dev.port_mask = fdtdec_get_int(blob, node, "port-mask", 0);
	if (soho_dev.phy_addr == 0)
		soho_dev.addr_mode = 0;  /* Single Addressing mode */
	else
		soho_dev.addr_mode = 1;  /* Multi Addressing mode */

	soho_dev.id = mv88e6xxx_get_switch_id(&soho_dev);

	soho_dev.cpu_port = fdtdec_get_int(blob, node, "cpu-port", -1);
	if (soho_dev.cpu_port != -1) {
		u16 reg;

		/* For 88e6390X switch we need to configure C_MODE field
		 * in Port Status Register to 0xb (2500 base-x).
		 * NOTE: Port Status Register is generally RO, but it can
		 * be written for port9 and port10 (cpu ports).
		 */
		if ((soho_dev.id >> 4) == PORT_SWITCH_ID_PROD_NUM_6390X) {
			reg = mv88e6xxx_read_register(
				&soho_dev, REG_PORT(soho_dev.cpu_port),
				PORT_STATUS);
			reg &= ~PORT_STATUS_CMODE_MASK;
			reg |= PORT_STATUS_CMODE_2500BASE_X;
			ret = mv88e6xxx_write_register(
				&soho_dev, REG_PORT(soho_dev.cpu_port),
				PORT_STATUS, reg);
		} else {
			reg = mv88e6xxx_read_register(
				&soho_dev, REG_PORT(soho_dev.cpu_port),
				PORT_PCS_CTRL);
			/* CPU port is forced link-up, duplex and 1GB speed */
			reg &= ~PORT_PCS_CTRL_UNFORCED;
			reg |= PORT_PCS_CTRL_FORCE_LINK |
			       PORT_PCS_CTRL_LINK_UP |
			       PORT_PCS_CTRL_DUPLEX_FULL |
			       PORT_PCS_CTRL_FORCE_DUPLEX |
			       PORT_PCS_CTRL_1000;

			if ((soho_dev.id >> 4) == PORT_SWITCH_ID_PROD_NUM_6341 ||
				(soho_dev.id >> 4) == PORT_SWITCH_ID_PROD_NUM_6361) {
				/* Configure RGMII Delay on cpu port */
				reg |= PORT_PCS_CTRL_FORCE_SPEED |
				       PORT_PCS_CTRL_RGMII_DELAY_TXCLK |
				       PORT_PCS_CTRL_RGMII_DELAY_RXCLK;
			}

			ret = mv88e6xxx_write_register(
				&soho_dev, REG_PORT(soho_dev.cpu_port),
				PORT_PCS_CTRL, reg);
		}

		if (ret)
			return ret;
	}

	/* Force port setup */
	for (port = 0; port < sizeof(soho_dev.port_mask) * 8; port++) {
		if (!(soho_dev.port_mask & BIT(port)))
			continue;

		/* Set port control register */
		mv88e6xxx_write_register(&soho_dev,
					 REG_PORT(port),
					 PORT_CONTROL,
					 PORT_CONTROL_STATE_FORWARDING |
					 PORT_CONTROL_FORWARD_UNKNOWN |
					 PORT_CONTROL_FORWARD_UNKNOWN_MC |
					 PORT_CONTROL_USE_TAG |
					 PORT_CONTROL_USE_IP |
					 PORT_CONTROL_TAG_IF_BOTH);
		/* Set port based vlan table */
		mv88e6xxx_write_register(&soho_dev,
					 REG_PORT(port),
					 PORT_BASE_VLAN,
					 soho_dev.port_mask & ~BIT(port));

		if (port == soho_dev.cpu_port)
			continue;

		/* Set phy copper control for lan ports */
		mv88e6xxx_write_phy_register(&soho_dev,
					     REG_PORT(port),
					     0,
					     PHY_COPPER_CONTROL,
					     PHY_COPPER_CONTROL_SPEED_1G |
					     PHY_COPPER_CONTROL_DUPLEX |
					     PHY_COPPER_CONTROL_AUTO_NEG_EN);
	}

	soho_dev_handle = &soho_dev;

	return 0;
}

static int mv88e6xxx_dump_port(struct mv88e6xxx_dev *dev, int port)
{
	int i, val = 0;
	static const struct {
		const char *desc;
		uint8_t reg;
	} regs_desc[] = {
		{ "Port Status", 0 },
		{ "Physical Control", 1 },
		{ "Jamming Control", 2 },
		{ "Switch Identifier", 3 },
		{ "Port Control", 4 },
		{ "Port Control 1", 5 },
		{ "Port Base VLAN Map", 6 },
		{ "Default VLAN ID & Priority", 7 },
		{ "Port Control 2", 8 },
		{ "Egress Rate Control", 9 },
		{ "Egress Rate Control 2", 10 },
		{ "Port Association Vector", 11 },
		{ "Port ATU Control", 12 },
		{ "Override", 13 },
		{ "Policy Control", 14 },
		{ "Port Ether Type", 15 },
		{ "LED Control", 22 },
		{ "Tag Remap L", 24 },
		{ "Tag Remap H", 25 },
		{ "Queue Counters", 27 },
		{ "Queue Control", 28 },
		{ "Queue Control 2", 29 },
		{ "Cut Through Control", 30 },
		{ "Debug Counters", 31 },
	};

	if (!dev) {
		printf("Switch Device not found\n");
		return -ENODEV;
	}
	printf("====================================================\n");
	printf("Port# %d\n", port);
	for (i = 0; i < ARRAY_SIZE(regs_desc); i++) {
		val = mv88e6xxx_read_register(dev, REG_PORT(port),
				regs_desc[i].reg);
		if (val < 0) {
			printf("Unable read the register\n");
			break;
		}
		printf("%-*s: REG[0x%02X] - 0x%04X\n", 32, regs_desc[i].desc,
			regs_desc[i].reg, val);
	}
	printf("====================================================\n");

	return 0;
}

static int mv88e6xxx_g1_get_monitor_mgmt_ctrl(struct mv88e6xxx_dev *dev,
	int reg, uint16_t *val)
{
	int ret;

	if (!dev) {
		printf("Switch Device not found\n");
		return -ENODEV;
	}

	ret = mv88e6xxx_write_register(dev, REG_GLOBAL, 0x1A,
			(reg & 0x3F) << 8);
	if (ret < 0) {
		printf("Unable write the register\n");
		return ret;
	}

	ret = mv88e6xxx_read_register(dev, REG_GLOBAL, 0x1A);
	if (val < 0) {
		printf("Unable read the register\n");
		return ret;
	}

	*val = (uint16_t)ret;

	return 0;
}

static int mv88e6xxx_dump_g1_monitor_mgmt(struct mv88e6xxx_dev *dev)
{
	int i, ret = 0;
	uint16_t val = 0;

	static const struct {
		const char *desc;
		uint8_t reg;
	} regs_desc[] = {
		{ "Rsvd2CpuEnablesL", 0 },
		{ "Rsvd2CpuEnablesH", 1 },
		{ "IngressMonitorDest", 0x20 },
		{ "EgressMonitorDest", 0x21 },
		{ "MGMTPri", 0x30 },
	};

	if (!dev) {
		printf("Switch Device not found\n");
		return -ENODEV;
	}

	printf("Monitor & MGMT Control Register: 0x%02X\n", 26);
	printf("++++++++\n");
	for (i = 0; i < ARRAY_SIZE(regs_desc); i++) {
		ret = mv88e6xxx_g1_get_monitor_mgmt_ctrl(dev, regs_desc[i].reg, &val);
		if (ret < 0) {
			printf("Unable read the register\n");
			break;
		}
		printf("    %-*s: REG[0x%02X] - 0x%02X\n", 24, regs_desc[i].desc,
			regs_desc[i].reg, val & 0xFF);
	}
	printf("++++++++\n");

	return 0;
}

static int mv88e6xxx_dump_g1(struct mv88e6xxx_dev *dev)
{
	int i, val = 0;
	static const struct {
		const char *desc;
		uint8_t reg;
	} regs_desc[] = {
		{ "Switch Global Status Register", 0 },
		{ "ATU FID Register", 1 },
		{ "VTU FID Register", 2 },
		{ "VTU SID Register", 3 },
		{ "Switch Global Control Register", 4 },
		{ "VTU Operation Register", 5 },
		{ "VTU VID Register", 6 },
		{ "VTU/STU Data Register P0_3", 7 },
		{ "VTU/STU Data Register P4_5", 8 },
		{ "VTU/STU Data Register for VTU", 9 },
		{ "ATU Control Register", 10 },
		{ "ATU Operation Register", 11 },
		{ "ATU Data Register", 12 },
		{ "ATU MAC Address Register 0_1", 13 },
		{ "ATU MAC Address Register 2_3", 14 },
		{ "ATU MAC Address Register 4_5", 15 },
		{ "IEEE-PRI Register", 24 },
		{ "Mapping Table", 25 },
		{ "Monitor & MGMT Control Register", 26 },
		{ "Total Free Counter", 27 },
		{ "Global Control 2", 28 },
		{ "Stats Operation Register", 29 },
		{ "Stats Counter Register b3_2", 30 },
		{ "Stats Counter Register b1_0", 31 },
	};

	if (!dev) {
		printf("Switch Device not found\n");
		return -ENODEV;
	}
	printf("====================================================\n");
	printf("Switch Global 1 Registers: 0x1B\n");
	for (i = 0; i < ARRAY_SIZE(regs_desc); i++) {
		if (regs_desc[i].reg == 26) {
			mv88e6xxx_dump_g1_monitor_mgmt(dev);
			continue;
		}
		val = mv88e6xxx_read_register(dev, REG_GLOBAL, regs_desc[i].reg);
		if (val < 0) {
			printf("Unable read the register\n");
			break;
		}
		printf("%-*s: REG[0x%02X] - 0x%04X\n", 32, regs_desc[i].desc,
			regs_desc[i].reg, val);
	}
	printf("====================================================\n");

	return 0;
}

static int mv88e6xxx_dump_g2(struct mv88e6xxx_dev *dev)
{
	int i, val = 0;
	static const struct {
		const char *desc;
		uint8_t reg;
	} regs_desc[] = {
		{ "Interrupt Source Register", 0 },
		{ "Interrupt Mask Register", 1 },
		{ "Flow Control Delay Register", 4 },
		{ "Switch Management Register", 5 },
		{ "Device Mapping Table Register", 6 },
		{ "LAG Mask Table Register", 7 },
		{ "Trunk Mapping Register", 8 },
		{ "Ingress Rate Command Register", 9 },
		{ "Ingress Rate Data Register", 10 },
		{ "Cross Chip Port VLAN Addr Register", 11 },
		{ "Cross Chip Port VLAN Data Register", 12 },
		{ "Switch MAC/WoL/WoF register", 13 },
		{ "ATU Stats", 14 },
		{ "Priority Override Table", 15 },
		{ "I2C Block register", 16 },
		{ "Energy Management Register", 18 },
		{ "IMP Communication/Debug Register", 19 },
		{ "EEPROM Command", 20 },
		{ "EEPROM Addr", 21 },
		{ "AVB Command Register", 22 },
		{ "AVB Data Register", 23 },
		{ "SMI PHY Command for SMI Access", 24 },
		{ "SMI PHY Data Register", 25 },
		{ "Scratch and Misc", 26 },
		{ "Watch Dog Control Register", 27 },
		{ "QoS Weights Register", 28 },
		{ "Misc Register", 29 },
		{ "Cut Through Control Register", 31 },
	};

	if (!dev) {
		printf("Switch Device not found\n");
		return -ENODEV;
	}
	printf("====================================================\n");
	printf("Switch Global 2 Registers: 0x1C\n");
	for (i = 0; i < ARRAY_SIZE(regs_desc); i++) {
		val = mv88e6xxx_read_register(dev, REG_GLOBAL2, regs_desc[i].reg);
		if (val < 0) {
			printf("Unable read the register\n");
			break;
		}
		printf("%-*s: REG[0x%02X] - 0x%04X\n", 36, regs_desc[i].desc,
			regs_desc[i].reg, val);
	}
	printf("====================================================\n");

	return 0;
}

static int mv88e6xxx_dump_regs(struct mv88e6xxx_dev *dev, int reg)
{
	// only support 6341 & 6141
	if ((soho_dev.id >> 4) == PORT_SWITCH_ID_PROD_NUM_6341 ||
		(soho_dev.id >> 4) == PORT_SWITCH_ID_PROD_NUM_6141) {

		if (reg >= REG_PORT(0) && reg <= REG_PORT(5)) {
			return mv88e6xxx_dump_port(dev, reg - REG_PORT(0));
		} else if (reg == REG_GLOBAL) {
			return mv88e6xxx_dump_g1(dev);
		} else if (reg == REG_GLOBAL2) {
			return mv88e6xxx_dump_g2(dev);
		}
	}
	return 0;
}

static int sw_resolve_options(char *str)
{
	if (strcmp(str, "info") == 0)
		return SW_INFO;
	else if (strcmp(str, "read") == 0)
		return SW_READ;
	else if (strcmp(str, "write") == 0)
		return SW_WRITE;
	else if (strcmp(str, "phy_read") == 0)
		return SW_PHY_READ;
	else if (strcmp(str, "phy_write") == 0)
		return SW_PHY_WRITE;
	else if (strcmp(str, "link") == 0)
		return SW_LINK;
	else if (strcmp(str, "dump") == 0)
		return SW_DUMP;
	else
		return SW_NA;
}

static int do_sw(cmd_tbl_t *cmdtp, int flag, int argc, char * const argv[])
{
	struct mv88e6xxx_dev *dev;
	int port, reg, page, val = 0, ret = 0;

	dev = soho_dev_handle;

	if (!dev) {
		printf("Switch Device not found\n");
		return -ENODEV;
	}

	switch (sw_resolve_options(argv[1])) {
	case SW_INFO:
		mv88e6xxx_display_switch_info(dev);
		break;
	case SW_READ:
		if (argc < 4) {
			printf("Syntax Error: switch read <port> <reg>\n");
			return 1;
		}
		port = (int)simple_strtoul(argv[2], NULL, 16);
		reg  = (int)simple_strtoul(argv[3], NULL, 16);
		ret = mv88e6xxx_read_register(dev, REG_PORT(port), reg);
		if (ret < 0) {
			printf("Failed: Read  - switch port: 0x%X, ", port);
			printf("reg: 0x%X, ret: %d\n", reg, ret);
		} else {
			printf("Read - switch port: 0x%X, ", port);
			printf("reg: 0x%X, val: 0x%X\n", reg, ret);
		}
		break;

	case SW_WRITE:
		if (argc < 5) {
			printf("Syntax Error: ");
			printf("switch write <port> <reg> <val>\n");
			return 1;
		}
		port = (int)simple_strtoul(argv[2], NULL, 16);
		reg  = (int)simple_strtoul(argv[3], NULL, 16);
		val  = (int)simple_strtoul(argv[4], NULL, 16);
		ret = mv88e6xxx_write_register(dev, REG_PORT(port), reg,
					       (unsigned short)val);
		if (ret < 0) {
			printf("Failed: Write - switch port: 0x%X, ", port);
			printf("reg: 0x%X, val: 0x%X, ret: %d\n",
			       reg, val, ret);
		} else {
			printf("Read  - switch port: 0x%X, ", port);
			printf("reg: 0x%X, val: 0x%X\n",
			       reg, val);
		}
		break;

	case SW_PHY_READ:
		if (argc < 5) {
			printf("Syntax Error: ");
			printf("switch phy_read <port> <page> <reg>\n");
			return 1;
		}
		port = (int)simple_strtoul(argv[2], NULL, 16);
		page = (int)simple_strtoul(argv[3], NULL, 16);
		reg  = (int)simple_strtoul(argv[4], NULL, 16);
		ret = mv88e6xxx_read_phy_register(dev, REG_PORT(port),
						  page, reg);
		if (ret < 0) {
			printf("Failed: Read - switch port: 0x%X, ", port);
			printf("page: 0x%X, reg: 0x%X\n, ret: %d",
			       page, reg, ret);
		} else {
			printf("Read - switch port: 0x%X, ", port);
			printf("page: 0x%X, reg: 0x%X, val: 0x%X\n",
			       page, reg, ret);
		}
		break;

	case SW_PHY_WRITE:
		if (argc < 6) {
			printf("Syntax Error: ");
			printf("switch phy_write <port> <page> <reg> <val>\n");
			return 1;
		}
		port = (int)simple_strtoul(argv[2], NULL, 16);
		page = (int)simple_strtoul(argv[3], NULL, 16);
		reg  = (int)simple_strtoul(argv[4], NULL, 16);
		val  = (int)simple_strtoul(argv[5], NULL, 16);
		ret = mv88e6xxx_write_phy_register(dev, REG_PORT(port),
						   page, reg,
						   (unsigned short)val);
		if (ret < 0) {
			printf("Failed: Write - switch port: 0x%X, ", port);
			printf("page: 0x%X, reg: 0x%X, val: 0x%X, ret: %d\n",
			       page, reg, val, ret);
		} else {
			printf("Read - switch port: 0x%X, ", port);
			printf("page: 0x%X, reg: 0x%X, val: 0x%X\n",
			       page, reg, val);
		}
		break;

	case SW_LINK:
		if (argc < 3) {
			printf("Error: Too few arguments\n");
			return 1;
		}
		port = (int)simple_strtoul(argv[2], NULL, 16);
		ret = mv88e6xxx_get_link_status(dev, port);
		break;

	case SW_DUMP:
		if (argc < 3) {
			printf("Syntax Error: switch dump <all | port [0-5] | g1 | g2>\n");
			return 1;
		}

		if (strcmp(argv[2], "all") == 0) {
			for (port = 0; port < 6; port++) {
				mv88e6xxx_dump_port(dev, REG_PORT(port));
			}
			mv88e6xxx_dump_regs(dev, REG_GLOBAL);
			mv88e6xxx_dump_regs(dev, REG_GLOBAL2);
		} else if (strcmp(argv[2], "port") == 0) {
			if (argc < 4) {
				printf("Syntax Error: switch dump port <0-5>\n");
				return 1;
			}
			port  = (int)simple_strtoul(argv[3], NULL, 16);
			mv88e6xxx_dump_regs(dev, REG_PORT(port));
		} else if (strcmp(argv[2], "g1") == 0) {
			mv88e6xxx_dump_regs(dev, REG_GLOBAL);
		} else if (strcmp(argv[2], "g2") == 0) {
			mv88e6xxx_dump_regs(dev, REG_GLOBAL2);
		} else {
			printf("Syntax Error: switch dump <all | port | g1 | g2>\n");
		}
		break;
	case SW_NA:
		printf("\"switch %s\" - Wrong command. Try \"help switch\"\n",
		       argv[1]);

	default:
		break;
	}
	return 0;
}

/***************************************************/
U_BOOT_CMD(
	switch,	6,	1,	do_sw,
	"Switch Access commands",
	"switch info - Display switch information\n"
	"switch read <port> <reg> - read switch register <reg> of a <port>\n"
	"switch write <port> <reg> <val> - write <val> to switch register <reg> of a <port>\n"
	"switch phy_read <port> <page> <reg> - read internal switch phy register <reg> at <page> of a switch <port>\n"
	"switch phy_write <port> <page> <reg> <val>- write <val> to internal phy register at <page> of a <port>\n"
	"switch link <port> - Display link state and speed of a <port>\n"
	"switch dump <all | port [0-5] | g1 | g2> - Dump switch registers\n"
);
