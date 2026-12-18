"""Project the compatible ARM frontend onto the MCU profile without NEON.
Retained frontend text keeps its original LGPL notice.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    meson = read("target/arm/tcg/meson.build")
    for name in ("neon-shared", "neon-dp", "neon-ls"):
        line = f"  decodetree.process('{name}.decode', extra_args: '--decode=disas_{name.replace('-', '_')}'),\n"
        meson = once(meson, line, "")
    for name in ("translate-neon.c", "neon_helper.c"):
        meson = once(meson, f"  '{name}',", "")
    outputs["target/arm/tcg/meson.build"] = meson.encode()
    helper = read("target/arm/helper.h")
    start, end = helper.index("/* neon_helper.c */"), helper.index("/* iwmmxt_helper.c */")
    # These four helpers belong to the compatible vec_helper.c, not the
    # excluded runtime. Keep their formal declarations for retained consumers.
    keep = {"neon_qrdmlah_s16", "neon_qrdmlah_s32", "neon_qrdmlsh_s16", "neon_qrdmlsh_s32"}
    block = helper[start:end]
    declarations = re.findall(r'^DEF_HELPER[^\n]+\n', block, re.M)
    if len(declarations) != 152: raise ValueError("unexpected NEON helper declaration group")
    kept = [line for line in declarations if re.search(r'\((\w+)', line)[1] in keep]
    if len(kept) != 4: raise ValueError("missing shared vector declarations")
    helper = helper[:start] + "/* Retained shared vector helpers. */\n" + ''.join(kept) + "\n" + helper[end:]
    for name in ("neon_qunzip16", "neon_qunzip32", "neon_qunzip8", "neon_qzip16", "neon_qzip32", "neon_qzip8",
                 "neon_unzip16", "neon_unzip8", "neon_zip16", "neon_zip8"):
        helper, count = re.subn(r'^DEF_HELPER[^\n]*\(' + name + r',[^\n]*\n', '', helper, flags=re.M)
        if count != 1: raise ValueError("missing NEON runtime declaration: " + name)
    outputs["target/arm/helper.h"] = helper.encode()
    translator = read("target/arm/tcg/translate.c")
    a = translator.index("    if ((insn & 0xef000000) == 0xef000000) {")
    b = translator.index("    /*\n     * TODO: Perhaps merge these into one decodetree output file.", a)
    translator = translator[:a] + translator[b:]
    translator = once(translator, '''disas_vfp_uncond(s, insn) ||
            disas_neon_dp(s, insn) ||
            disas_neon_ls(s, insn) ||
            disas_neon_shared(s, insn)''', 'disas_vfp_uncond(s, insn)')
    translator = once(translator, '        disas_neon_shared(s, insn) ||\n', '')
    if re.search(r'disas_neon_\w+\(', translator): raise ValueError("NEON decoder remains")
    outputs["target/arm/tcg/translate.c"] = translator.encode()
    # Keep the scalar rounding generators and the two insert generators used
    # by MVE. Their source and license remain upstream; no helper emulation.
    vector = read("target/arm/tcg/gengvec.c")
    result = vector[:vector.index("static void gen_gvec_fn3_qc")]
    for name in ("gen_srshr32_i32", "gen_srshr64_i64", "gen_urshr32_i32", "gen_urshr64_i64"):
        match = re.search(r'^void ' + name + r'\([^{}]*\n\{.*?^\}\n', vector, re.M | re.S)
        if not match: raise ValueError("missing retained scalar generator: " + name)
        result += match[0] + "\n"
    result += vector[vector.index("static void gen_shr8_ins_i64"):vector.index("static void gen_mla8_i32")]
    outputs["target/arm/tcg/gengvec.c"] = result.encode()
    cpu = read("target/arm/cpu.c")
    marker = "    /* If we needed to query the host kernel for the CPU features"
    cpu = once(cpu, marker, '''    /* The library intentionally omits the A/R profile NEON runtime. */
    if (!arm_feature(env, ARM_FEATURE_M) || arm_feature(env, ARM_FEATURE_NEON)) {
        error_setg(errp, "Only Cortex-M CPUs without NEON are available in the LQEMU MCU library profile");
        return;
    }

''' + marker)
    outputs["target/arm/cpu.c"] = cpu.encode()
    inputs.append(Path(__file__).resolve())
    return ["target/arm/tcg/neon_helper.c", "target/arm/tcg/translate-neon.c"]
