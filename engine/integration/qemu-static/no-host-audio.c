/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The MCU profile has no QEMU host playback, recording or sound cards.
 * MCU signal timing and Core audio output belong to their own models.
 */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-audio.h"
#include "qemu/error-report.h"
#include "audio/audio.h"
#include "hw/audio/soundhw.h"

#define UNAVAILABLE "Host audio is unavailable in the LQEMU MCU library profile"

static G_NORETURN void reject(void)
{
    error_report(UNAVAILABLE);
    exit(EXIT_FAILURE);
}

void audio_parse_option(const char *opt)
{
    reject();
}

void audio_define(Audiodev *audio)
{
    reject();
}

void audio_define_default(Audiodev *dev, Error **errp)
{
    error_setg(errp, UNAVAILABLE);
}

AudioState *audio_state_by_name(const char *name, Error **errp)
{
    error_setg(errp, UNAVAILABLE);
    return NULL;
}

const char *audio_get_id(QEMUSoundCard *card)
{
    /* Only an unbound property is valid: no AudioState can be created. */
    assert(!card->state);
    return "";
}

AudiodevList *qmp_query_audiodevs(Error **errp)
{
    return NULL;
}

void audio_help(void)
{
    puts(UNAVAILABLE);
}

void show_valid_soundhw(void)
{
    puts(UNAVAILABLE);
}

void select_soundhw(const char *name, const char *audiodev)
{
    reject();
}

/* Normal startup/shutdown has no audio state to initialize or release. */
void audio_create_default_audiodevs(void) {}
void audio_init_audiodevs(void) {}
void audio_cleanup(void) {}
void soundhw_init(void) {}
