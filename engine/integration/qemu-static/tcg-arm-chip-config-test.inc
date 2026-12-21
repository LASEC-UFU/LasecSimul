/* Descriptor-to-native construction preflight. SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_core_chip.h"
#include "lqemu/chip_cpu.h"
#include "chip-profile.h"
static LqChipCpuConfig chip_expected;
static void chip_profile_plan(LqTcgArmCoreConfig *config)
{
    CHECK(lq_chip_cpu_config(chip_profile_image,sizeof(chip_profile_image),&chip_expected));
    CHECK(lq_tcg_arm_core_config_image(chip_profile_image,sizeof(chip_profile_image),config)==0);
    model_period_ps=UINT64_C(1000000000000)/chip_expected.reset_hz;
    CHECK(model_period_ps*chip_expected.reset_hz==UINT64_C(1000000000000));
}
static void chip_profile_refusals(LqTcgArmCore *fresh)
{
    LqTcgArmCoreConfig sentinel={"untouched",123,7,5},out=sentinel;
    CHECK(lq_tcg_arm_core_config_image(chip_profile_legacy,sizeof(chip_profile_legacy),&out)==-EPROTONOSUPPORT);
    CHECK(!memcmp(&out,&sentinel,sizeof(out)));
    LqChipView view;CHECK(lq_chip_open(&view,chip_profile_image,sizeof(chip_profile_image)));
    size_t offset=lq_chip_record(&view,LQ_CHIP_CPU,0)-chip_profile_image;
    uint8_t *bad=g_memdup2(chip_profile_image,sizeof(chip_profile_image));
    for(unsigned i=0;i<5;++i) {
        memcpy(bad,chip_profile_image,sizeof(chip_profile_image));int expected=-ENOTSUP;
        if(i==0) {bad[0]^=1;expected=-EBADMSG;}
        if(i==1) stl_le_p(bad+offset,lq_chip_word(chip_profile_image+offset,1));
        if(i==2) stl_le_p(bad+offset+16,0);
        if(i==3) stl_le_p(bad+offset+16,2);
        if(i==4) stl_le_p(bad+offset+12,65536);
        out=sentinel;CHECK(lq_tcg_arm_core_config_image(bad,sizeof(chip_profile_image),&out)==expected);
        CHECK(!memcmp(&out,&sentinel,sizeof(out)));
        Error *error=NULL;
        CHECK(lq_tcg_arm_core_realize_image(fresh,bad,sizeof(chip_profile_image),&error)==expected && error);
        CHECK(!first_cpu && !lq_tcg_arm_core_cpu(fresh));error_free(error);
    }
    g_free(bad);
}
