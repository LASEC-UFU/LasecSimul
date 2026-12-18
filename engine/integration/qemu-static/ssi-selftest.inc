/* Opt-in actual QOM/SSI contract test, development profile only.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "sysemu/sysemu.h"
#include "hw/irq.h"
typedef struct LqSsiProbe { SSIPeripheral parent; uint32_t response, last; unsigned calls, changes; bool old_level; } LqSsiProbe;
static unsigned lq_ssi_test_checks;
#define LQ_SSI_CHECK(test) do { ++lq_ssi_test_checks; if (!(test)) { fprintf(stderr, "[LQEMU_SSI_TEST] failed line %d\n", __LINE__); abort(); } } while (0)
static uint32_t lq_ssi_probe_transfer(SSIPeripheral *dev, uint32_t output) {
    LqSsiProbe *probe = (LqSsiProbe *)dev; probe->last = output; ++probe->calls; return probe->response;
}
static int lq_ssi_probe_select(SSIPeripheral *dev, bool level) {
    LqSsiProbe *probe = (LqSsiProbe *)dev;
    probe->old_level = dev->cs; ++probe->changes;
    LQ_SSI_CHECK(level != dev->cs);
    return 0;
}
static void lq_ssi_probe_realize(SSIPeripheral *dev, Error **errp) { (void)dev; (void)errp; }
static void lq_ssi_probe_class(ObjectClass *klass, void *data) {
    SSIPeripheralClass *c = SSI_PERIPHERAL_CLASS(klass);
    intptr_t mode = (intptr_t)data;
    c->realize = lq_ssi_probe_realize; c->transfer = lq_ssi_probe_transfer; c->set_cs = lq_ssi_probe_select;
    c->cs_polarity = mode == 1 ? SSI_CS_LOW : mode == 2 ? SSI_CS_HIGH : SSI_CS_NONE;
    if (mode == 3) c->transfer_raw = lq_ssi_probe_transfer;
}
static void lq_ssi_test_machine(Notifier *notify, void *data) {
    (void)notify; (void)data;
    DeviceState *parent = qdev_new("lq-ssi-test-parent");
    qdev_realize(parent, NULL, &error_abort);
    SSIBus *bus = ssi_create_bus(parent, "contract-test");
    LQ_SSI_CHECK(ssi_transfer(bus, UINT32_MAX) == 0 && ssi_get_cs(bus, 0) == NULL);
    LqSsiProbe *probes[4];
    for (unsigned i = 0; i < 4; ++i) {
        char name[40]; snprintf(name, sizeof(name), "lq-ssi-test-%u", i);
        DeviceState *dev = qdev_new(name); qdev_prop_set_uint8(dev, "cs", i);
        probes[i] = (LqSsiProbe *)dev; probes[i]->response = 1u << i;
        LQ_SSI_CHECK(ssi_realize_and_unref(dev, bus, &error_abort));
        LQ_SSI_CHECK(ssi_get_cs(bus, i) == dev);
    }
    LQ_SSI_CHECK(ssi_transfer(bus, 0x12345678) == (1 | 2 | 8));
    LQ_SSI_CHECK(probes[0]->calls == 1 && probes[1]->calls == 1 && !probes[2]->calls && probes[3]->calls == 1);
    LQ_SSI_CHECK(probes[1]->last == 0x12345678);
    qemu_irq low = qdev_get_gpio_in_named(DEVICE(probes[1]), SSI_GPIO_CS, 0);
    qemu_irq high = qdev_get_gpio_in_named(DEVICE(probes[2]), SSI_GPIO_CS, 0);
    qemu_set_irq(low, 0); LQ_SSI_CHECK(!probes[1]->changes);
    qemu_set_irq(low, 1); qemu_set_irq(low, 1);
    LQ_SSI_CHECK(probes[1]->changes == 1 && !probes[1]->old_level && probes[1]->parent.cs);
    qemu_set_irq(high, 1);
    LQ_SSI_CHECK(ssi_transfer(bus, 13) == (1 | 4 | 8));
    LQ_SSI_CHECK(probes[1]->calls == 1 && probes[2]->calls == 1);
    DeviceState *duplicate = qdev_new("lq-ssi-test-1"); qdev_prop_set_uint8(duplicate, "cs", 1);
    Error *error = NULL;
    LQ_SSI_CHECK(!ssi_realize_and_unref(duplicate, bus, &error) && error != NULL); error_free(error);
    LQ_SSI_CHECK(ssi_get_cs(bus, 1) == DEVICE(probes[1]) && ssi_get_cs(bus, 99) == NULL);
    for (unsigned i = 0; i < 4; ++i) {
        DeviceState *dev = DEVICE(probes[i]); object_ref(OBJECT(dev));
        qdev_unrealize(dev); object_unparent(OBJECT(dev)); object_unref(OBJECT(dev));
    }
    LQ_SSI_CHECK(ssi_transfer(bus, 42) == 0 && ssi_get_cs(bus, 1) == NULL);
    qdev_unrealize(parent); object_unparent(OBJECT(parent)); object_unref(OBJECT(parent));
    fprintf(stderr, "[LQEMU_SSI_TEST] passed %u checks\n", lq_ssi_test_checks);
    fflush(stderr);
}
static void lq_ssi_test_register(void) {
    const char *enabled = getenv("LASECSIMUL_SSI_SELFTEST");
    if (!enabled || strcmp(enabled, "1")) return;
    static const TypeInfo parent = {.name = "lq-ssi-test-parent", .parent = TYPE_DEVICE, .instance_size = sizeof(DeviceState)};
    type_register_static(&parent);
    for (unsigned i = 0; i < 4; ++i) {
        char name[40]; snprintf(name, sizeof(name), "lq-ssi-test-%u", i);
        TypeInfo info = {.name = name, .parent = TYPE_SSI_PERIPHERAL, .instance_size = sizeof(LqSsiProbe),
                         .class_init = lq_ssi_probe_class, .class_data = (void *)(intptr_t)i};
        type_register(&info);
    }
    static Notifier notifier = {.notify = lq_ssi_test_machine};
    qemu_add_machine_init_done_notifier(&notifier);
}
type_init(lq_ssi_test_register)
#undef LQ_SSI_CHECK
