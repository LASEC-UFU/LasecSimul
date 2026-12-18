/* Static MCU SSI device facade, independently implemented.
 * Frame/selection rules belong to the owned signal component.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/ssi/ssi.h"
#include "hw/qdev-properties.h"
#include "qapi/error.h"
#include "qemu/module.h"
#include "migration/vmstate.h"
#include "lqemu/spi.h"

struct SSIBus { BusState parent_obj; };
static const char lq_ssi_bus_type[] = "SSI";
DeviceState *ssi_get_cs(SSIBus *bus, uint8_t index) {
    BusChild *entry;
    QTAILQ_FOREACH(entry, &BUS(bus)->children, sibling) {
        if (SSI_PERIPHERAL(entry->child)->cs_index == index) return entry->child;
    }
    return NULL;
}
static bool lq_ssi_address(BusState *bus, DeviceState *dev, Error **errp) {
    uint8_t index = SSI_PERIPHERAL(dev)->cs_index;
    if (!ssi_get_cs((SSIBus *)bus, index)) return true;
    error_setg(errp, "SSI chip-select %u already occupied (%s)", index, object_get_typename(OBJECT(dev)));
    return false;
}
static void lq_ssi_bus_class(ObjectClass *klass, void *data) {
    (void)data; BUS_CLASS(klass)->check_address = lq_ssi_address;
}
static LqSpiSelect lq_ssi_polarity(SSICSMode mode) {
    switch (mode) {
    case SSI_CS_LOW: return LQ_SPI_ACTIVE_LOW;
    case SSI_CS_HIGH: return LQ_SPI_ACTIVE_HIGH;
    default: return LQ_SPI_ALWAYS;
    }
}
static uint32_t lq_ssi_standard_transfer(void *opaque, uint32_t output) {
    SSIPeripheral *dev = opaque;
    return dev->spc->transfer(dev, output);
}
static uint32_t lq_ssi_selected_transfer(SSIPeripheral *dev, uint32_t output) {
    LqSpiTarget target = {dev, lq_ssi_standard_transfer, lq_ssi_polarity(dev->spc->cs_polarity), dev->cs, false};
    LqSpiFrame frame;
    lq_spi_frame_begin(&frame, output); lq_spi_frame_target(&frame, &target);
    return frame.input;
}
static void lq_ssi_changed(void *opaque, bool level) {
    SSIPeripheral *dev = opaque;
    if (dev->spc->set_cs) (void)dev->spc->set_cs(dev, level);
}
static void lq_ssi_gpio(void *opaque, int index, int level) {
    SSIPeripheral *dev = opaque;
    assert(index == 0);
    lq_spi_set_level(&dev->cs, level != 0, lq_ssi_changed, dev);
}
static void lq_ssi_realize(DeviceState *device, Error **errp) {
    SSIPeripheral *dev = SSI_PERIPHERAL(device);
    dev->spc = SSI_PERIPHERAL_GET_CLASS(dev);
    if (dev->spc->transfer_raw == lq_ssi_selected_transfer && dev->spc->cs_polarity != SSI_CS_NONE)
        qdev_init_gpio_in_named(device, lq_ssi_gpio, SSI_GPIO_CS, 1);
    if (dev->spc->realize) dev->spc->realize(dev, errp);
}
static Property lq_ssi_properties[] = {
    DEFINE_PROP_UINT8("cs", SSIPeripheral, cs_index, 0),
    DEFINE_PROP_END_OF_LIST(),
};
static void lq_ssi_device_class(ObjectClass *klass, void *data) {
    (void)data;
    DeviceClass *device = DEVICE_CLASS(klass);
    SSIPeripheralClass *serial = SSI_PERIPHERAL_CLASS(klass);
    device->bus_type = lq_ssi_bus_type;
    device->realize = lq_ssi_realize;
    if (!serial->transfer_raw) serial->transfer_raw = lq_ssi_selected_transfer;
    device_class_set_props(device, lq_ssi_properties);
}
SSIBus *ssi_create_bus(DeviceState *parent, const char *name) { return (SSIBus *)qbus_new(lq_ssi_bus_type, parent, name); }
bool ssi_realize_and_unref(DeviceState *device, SSIBus *bus, Error **errp) { return qdev_realize_and_unref(device, BUS(bus), errp); }
DeviceState *ssi_create_peripheral(SSIBus *bus, const char *type) {
    DeviceState *dev = qdev_new(type);
    (void)ssi_realize_and_unref(dev, bus, &error_fatal);
    return dev;
}
static uint32_t lq_ssi_raw_transfer(void *opaque, uint32_t output) {
    SSIPeripheral *dev = opaque;
    return dev->spc->transfer_raw(dev, output);
}
uint32_t ssi_transfer(SSIBus *bus, uint32_t output) {
    LqSpiFrame frame; BusChild *entry;
    lq_spi_frame_begin(&frame, output);
    QTAILQ_FOREACH(entry, &BUS(bus)->children, sibling) {
        LqSpiTarget target = {SSI_PERIPHERAL(entry->child), lq_ssi_raw_transfer, LQ_SPI_ALWAYS, false, true};
        lq_spi_frame_target(&frame, &target);
    }
    return frame.input;
}
/* Kept for device migration descriptions until migration is removed from the
 * MCU profile. This compatibility metadata does not implement migration. */
const VMStateDescription vmstate_ssi_peripheral = {
    .name = "SSISlave", .version_id = 1, .minimum_version_id = 1,
    .fields = (const VMStateField[]){ VMSTATE_BOOL(cs, SSIPeripheral), VMSTATE_END_OF_LIST() }
};
static void lq_ssi_register(void) {
    static const TypeInfo types[] = {
        {.name = "SSI", .parent = TYPE_BUS, .instance_size = sizeof(SSIBus), .class_init = lq_ssi_bus_class},
        {.name = TYPE_SSI_PERIPHERAL, .parent = TYPE_DEVICE, .class_size = sizeof(SSIPeripheralClass), .class_init = lq_ssi_device_class, .abstract = true},
    };
    for (size_t i = 0; i < G_N_ELEMENTS(types); ++i) type_register_static(&types[i]);
}
type_init(lq_ssi_register)
