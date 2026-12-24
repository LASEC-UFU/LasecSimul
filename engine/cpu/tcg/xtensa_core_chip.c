/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "lqemu/chip_cpu.h"
#include "xtensa_core_chip.h"
int lq_tcg_xtensa_core_config_image(const void *image,size_t size,unsigned core_id,LqTcgXtensaCoreConfig *out)
{
    if(!out || core_id>1)return -EINVAL;
    LqChipCpuConfig config;
    if(!lq_chip_cpu_config(image,size,&config))return -EBADMSG;
    if(config.format!=3)return -EPROTONOSUPPORT;
    if(!lq_chip_cpu_xtensa_config(image,size,&config))return -ENOTSUP;
    LqTcgXtensaCoreConfig plan={
        !strcmp(config.model,"esp32-lx6")?"esp32-lx6":"esp32s3-lx7",config.reset_hz,core_id};
    *out=plan;return 0;
}
int lq_tcg_xtensa_core_realize_image(LqTcgXtensaCore *core,const void *image,size_t size,unsigned core_id,Error **errp)
{
    LqTcgXtensaCoreConfig plan;
    int status=lq_tcg_xtensa_core_config_image(image,size,core_id,&plan);
    if(status){error_setg(errp,"invalid/unsupported Xtensa CPU descriptor (%d)",status);return status;}
    return lq_tcg_xtensa_core_realize(core,&plan,errp);
}
