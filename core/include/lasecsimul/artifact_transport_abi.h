#ifndef LASECSIMUL_ARTIFACT_TRANSPORT_ABI_H
#define LASECSIMUL_ARTIFACT_TRANSPORT_ABI_H

#include <stdint.h>

#define LASEC_AT_MAGIC UINT64_C(0x4C415443564E4251)
#define LASEC_AT_ABI_MAJOR 1u
#define LASEC_AT_ABI_MINOR 7u
#define LASEC_AT_MAX_LANES 16u
#define LASEC_AT_MAX_ENDPOINTS 64u
#define LASEC_AT_MAX_RESPONSES 16u
#define LASEC_AT_MAX_SNAPSHOTS 64u
#define LASEC_AT_EVENT_PAYLOAD 64u
/* 128 since 2026-11-01 (was 64): the ESP32 snapshot carries GPIO_IN/GPIO_IN1 [0,16), the 18 ADC pad
 * voltages [16,52), the 8 PCNT counters [56,72), the 6 MCPWM timer status words [72,96) and the TWAI
 * SR/TEC/REC [96,99) and, in byte 100, bit 0 = an interrupt of a Core-modeled peripheral is armed; the
 * touch sensor's external capacitance per SENS channel (0.1 pF) [104,124) and its last finished probe
 * [124,126). QEMU's VnextSnapshot (softmmu/vnext_b.c) matches. */
/* 256 since 1.6 (2026-12-17): the adapter's words 16-31 (mcu_abi.h 3.12 LSDN_GUEST_SNAPSHOT_WORDS), where the ESP family
 * says which outputs come back to the firmware by no path. The first 128 bytes stay where they were; an artifact reads the
 * rest only from a Core whose abi_minor is 6 or more. */
#define LASEC_AT_SNAPSHOT_BYTES 256u
#define LASEC_AT_BATCH_MAX_SEGMENTS 16u
#define LASEC_AT_KIND_READ_REQUEST 3u
#define LASEC_AT_KIND_WRITE 10u
#define LASEC_AT_KIND_BATCH 11u
/* ABI v1.3: consecutive writes to one register at one instant -- u64 address, u32 base, u32 step, then one
 * data byte per write (payload_bytes - LASEC_AT_WRITE_RUN_HEADER of them): write i carries
 * (base + i * step) | data[i]. A SPI transaction used to cost one event (and one guest timer) per byte. The
 * artifact sends it only when the control page's abi_minor is 3 or more: the Core that wrote it knows it. */
#define LASEC_AT_KIND_WRITE_RUN 12u
#define LASEC_AT_WRITE_RUN_HEADER 16u
/* ABI v1.7 (2026-12-17), C2A: a byte the guest's UART sees at a given instant -- u64 due (ns of the artifact's clock), then
 * the byte, the UART and the errors, as in C2A kind 2. An instant already gone delivers at once. A frame between two MCUs,
 * decoded beforehand from the transmitter's (mcu_abi.h 3.12): the receiver no longer stops at the end of every frame. The
 * Core sends it only to an artifact whose artifact_minor is 7 or more. */
#define LASEC_AT_C2A_UART_RX_AT 13u
/* ABI v1.3, lasec_at_event.flags of a WRITE: nothing acts on it before the artifact's next event, nor before
 * the instant in the u64 that follows its address and value (UINT64_MAX: no such instant). The Core applies it
 * in its place in the lane, at its own timestamp, but never stops the circuit for it alone. */
#define LASEC_AT_FLAG_DEFERRED 1u
/* ABI v1.3, core_i2c_accept: what the bus of an I2C controller answers, known beforehand. */
#define LASEC_AT_I2C_DIRECT 1u     /* transfers go straight to the devices; the bytes below hold */
#define LASEC_AT_I2C_OTHERS_NACK 2u /* no device answers to an address that is not below */
#define LASEC_AT_I2C_WATCHED 4u     /* 1.4: an instrument shows the wires: send every byte at its own instant */
/* 1.5: every device of the bus answers from what it was sent before, never from a pin, a voltage or the time (device ABI
 * 4.5, i2c_answers_alone), and no instrument shows the wires. The Core answers each step as soon as it sees it, before
 * its clock gets there, and the step moves no pad: it is no write the Core must catch up with. The artifact waits for the
 * reply alone, not for the Core's clock -- with other artifacts behind it, that clock may be far back. */
#define LASEC_AT_I2C_EARLY 8u
#define LASEC_AT_I2C_BUSES 4u
/* LASEC_AT_KIND_BATCH, one I2C operation: after the 12 bytes of the envelope, u8 controller (and in its
 * upper half, with EVENT, a tag that the reply brings back), u8 flags, u16 tx bytes, u16 rx
 * bytes, u64 SCL period (ns), the tx bytes. The first of them is the address byte of the transfer, which goes to the wire
 * only with START; in a continuation it just names the device. */
#define LASEC_AT_I2C_START 1u
#define LASEC_AT_I2C_STOP 2u        /* the transfer ends here for the device (the bus may still be held) */
#define LASEC_AT_I2C_READ 4u        /* with EVENT, without START and without rx bytes: what the byte being read gets (LAST_NACK) */
#define LASEC_AT_I2C_WIRE_STOP 8u   /* a STOP condition on the wire */
#define LASEC_AT_I2C_LAST_NACK 16u  /* the master answers NACK to the last byte it reads */
#define LASEC_AT_I2C_POSTED 32u     /* the artifact knows the result: no reply */
/* ABI v1.4, for a controller that the guest drives byte by byte. EVENT: the reply is a register event at
 * LSDN_I2C_CORE_REPLY of the controller when the operation ends, not the response slot of the lane: any number of
 * controllers may wait at once. START without tx bytes: only the START condition. SPLIT, with START: that condition is
 * already on the wire; the address byte follows. */
#define LASEC_AT_I2C_EVENT 64u
#define LASEC_AT_I2C_SPLIT 128u

typedef enum lasec_at_state { LASEC_AT_CREATED=0, LASEC_AT_STARTING=1,
    LASEC_AT_READY=2, LASEC_AT_RUNNING=3, LASEC_AT_STOPPING=4,
    LASEC_AT_STOPPED=5, LASEC_AT_FAILED=6 } lasec_at_state;

typedef struct lasec_at_event {
    uint64_t timestamp_ns, lane_sequence;
    uint32_t kind, flags, endpoint_id, payload_bytes;
    uint8_t payload[LASEC_AT_EVENT_PAYLOAD];
} lasec_at_event;

typedef struct lasec_at_region_descriptor {
    uint64_t offset, bytes;
    uint32_t stride, count;
} lasec_at_region_descriptor;
typedef struct lasec_at_endpoint_descriptor {
    uint32_t endpoint_id, kind;
    uint64_t q2c_offset, c2a_offset, snapshot_offset;
    uint32_t q2c_depth, event_stride, payload_limit, reserved;
} lasec_at_endpoint_descriptor;
typedef struct lasec_at_lane_descriptor {
    lasec_at_region_descriptor metadata, events;
    uint32_t depth, event_stride;
} lasec_at_lane_descriptor;
typedef struct lasec_at_snapshot_descriptor {
    lasec_at_region_descriptor storage;
    uint32_t schema_id, reserved;
} lasec_at_snapshot_descriptor;
typedef struct lasec_at_c2a_descriptor {
    lasec_at_region_descriptor metadata, events;
    uint32_t depth, event_stride;
} lasec_at_c2a_descriptor;
typedef struct lasec_at_control_page {
    uint64_t magic;
    uint32_t abi_major, abi_minor;
    uint64_t mapping_bytes, execution_id;
    uint32_t lane_count, response_slot_count, descriptor_count, descriptor_capacity;
    uint64_t descriptor_offset, q2c_offset, c2a_offset, snapshot_offset;
    uint64_t core_progress_ns, artifact_progress_ns;
    uint32_t core_state, artifact_state, core_fatal_code, artifact_fatal_code;
    uint64_t core_fatal_seq, artifact_fatal_seq, capability_bits;
    uint32_t endpoint_count, snapshot_count;
    uint64_t lane_descriptor_offset, response_slot_offset;
    uint64_t snapshot_descriptor_offset, c2a_descriptor_offset;
    /* ABI v1.1. Monotonic QEMU_CLOCK_VIRTUAL watermark, published periodically by a QEMUTimer
     * independent of any lane/endpoint activity -- conceptually equivalent to the legacy
     * transport's simu_event() heartbeat, but never published as a lane event and never causes
     * an electrical/dispatch effect. Store-release on the QEMU side, load-acquire on the Core
     * side. Consumed ONLY by McuComponent::pacingPositionNs() as a safe-frontier floor for
     * Scheduler::AdvanceLimitFn -- proves virtual time has genuinely elapsed even when the guest
     * is legitimately silent (WFI, no GPIO/I2C), so the Scheduler's pacing never mistakes an idle
     * guest for a stalled one. Must never feed McuComponent::latestVirtualTimeNs() (that getter
     * measures confirmed *applied* events, not mere elapsed time) and must never be read by the
     * VnextBArbiter or dispatched as if it were guest activity. */
    uint64_t artifact_virtual_time_ns;
    /* ABI v1.2 -- exact lockstep (Core sets `lockstep` before the artifact starts; QEMU honours it
     * only when it runs with -icount, i.e. its virtual clock is instruction-counted). All times are
     * on the artifact's virtual timeline (Core time minus the session origin).
     *  - The artifact never runs past `core_horizon_ns` (the next Core event that may change what
     *    the guest observes asynchronously: an armed GPIO interrupt, an I2C reply...) and holds its
     *    vCPUs, virtual clock frozen, whenever it needs the Core: on reaching that horizon, on a GPIO_IN
     *    read at or after `core_input_horizon_ns` (the next Core event of any kind -- it may move a
     *    pad) or after a write it has not synced yet, and right after a register write whose
     *    consequences the Core may deliver at once (any write while a GPIO interrupt is armed, and
     *    writes to peripherals other than GPIO/IO_MUX/UART/SPI/LEDC). To request a
     *    sync it stores artifact_virtual_time_ns = the instant it holds at, then increments
     *    `artifact_sync_seq` (release).
     *  - The Core never advances past artifact_virtual_time_ns. After processing every event up to
     *    an instant it stores core_horizon_ns, core_time_ns and then core_sync_seq = the
     *    artifact_sync_seq it had observed before reading the lanes (release).
     *  - The artifact releases the hold when core_sync_seq == artifact_sync_seq and core_time_ns
     *    reaches its instant; it first consumes responses and C2A, so inputs land at that instant.
     * Real-time lockstep (`lockstep_realtime` nonzero, also set before the artifact starts): with
     * every publish the Core also stores `core_realtime_schedule_ns`, the instant the simulation
     * should be at by its real-time pacing (0 = no pacing). When the host cannot execute the guest
     * fast enough to keep that schedule, the artifact stretches the virtual time of each instruction
     * (as if the CPU had wait states) instead of letting the whole simulation fall behind; it returns
     * to one instruction per CPU cycle as soon as the host keeps up. Timers, peripherals and every
     * Core sync stay on the same virtual timeline -- only instruction timing changes. The artifact
     * publishes the stretch it applies in `artifact_cpu_dilation_q16` (Q16.16, 65536 = exact).
     * ABI v1.3, doorbells: `core_awake` / `artifact_awake` odd = that side looks at what the other one
     * publishes before it sleeps, so the other may skip the doorbell. Before sleeping it adds one (even), issues
     * a full barrier and looks once more; the other side publishes, issues a full barrier and reads the field:
     * one of the two always sees the other. One doorbell for each even value is enough: whoever answers it
     * without waking that side moves to the next even value before it looks. 0: that side never said, always
     * ring. The Core still rings for a lane that was (nearly) full.
     * ABI v1.3, horizon: `core_horizon_ns` holds from the moment it is stored (release), not only as the answer to
     * a sync: an artifact that reaches its horizon takes the current one -- after the C2A published before it --
     * and goes on without a hold, or is held only until a later one shows up. Every write that may call for the
     * artifact at once still has its own sync. An artifact with `artifact_minor` >= 3 never goes more than 1 ms
     * past a write the Core has not worked on, so for it the Core's horizon is longer while nothing happens:
     * until `core_time_ns` (stored after the horizon, release) reaches the write, the horizon knows nothing of it.
     * `artifact_minor`: the minor version the artifact speaks, stored before it is READY (0: before 1.3).
     * `core_i2c_accept`, per I2C controller: LASEC_AT_I2C_* flags in the first byte, then in each byte 0x80 | the
     * 7-bit address of a device that acknowledges every write at once. A BATCH with flag 32 was sent on that
     * knowledge: the artifact already knows the result and waits for no reply. The artifact trusts the word only
     * after the Core ran a transfer of that controller with the pads as they are now.
     * ABI v1.4: `core_analog_horizon_ns`, until when the voltages of the snapshot hold within a tenth of mV. A capacitor
     * charges without any event, so core_input_horizon_ns says nothing of it: an ADC samples without a sync only before
     * both. UINT64_MAX: only an event changes them. Stored as core_input_horizon_ns is.
     * `core_i2c_accept_more`: core_i2c_accept of the controllers 2 and 3.
     * ABI v1.5: `core_report_ns`, an instant the Core needs this artifact to have proven: another artifact waits there for
     * the Core, which cannot pass an instant that one of them may still publish before. When its clock reaches it, the
     * artifact stores artifact_virtual_time_ns and rings the Core, without holding. Before, it said where it was only at
     * its own syncs, so two boards that each waited for a reply ran in turns. The Core stores it (release) and rings the
     * artifact's doorbell even while the vCPUs run; 0, or an instant already proven: nothing asked.
     * `core_peer_wait_ns`: host time (ns, it only grows) that a sync of this artifact waited because another artifact had
     * not proven its instant yet. The real-time stretch does not count it as a fixed cost: the others are behind by their
     * instruction time, which their own stretch gives back. */
    uint64_t artifact_sync_seq;
    uint64_t core_sync_seq;
    uint64_t core_time_ns;
    uint64_t core_horizon_ns;
    uint64_t core_input_horizon_ns;
    uint32_t lockstep, lockstep_realtime;
    uint64_t core_realtime_schedule_ns;
    uint32_t artifact_cpu_dilation_q16;
    uint32_t artifact_awake, core_awake;
    uint32_t artifact_minor;
    uint64_t core_i2c_accept[2];
    uint64_t core_analog_horizon_ns;
    uint64_t core_i2c_accept_more[2];
    uint64_t core_report_ns;
    uint64_t core_peer_wait_ns;
} lasec_at_control_page;
typedef struct lasec_at_response_slot {
    uint64_t request_seq, response_seq;
    int32_t status;
    uint32_t payload_bytes;
    uint8_t payload[LASEC_AT_EVENT_PAYLOAD];
} lasec_at_response_slot;
typedef struct lasec_at_ring_header { uint64_t write_seq, read_seq; } lasec_at_ring_header;
typedef struct lasec_at_snapshot {
    uint64_t publish_seq;
    uint8_t data[LASEC_AT_SNAPSHOT_BYTES];
} lasec_at_snapshot;

#endif
