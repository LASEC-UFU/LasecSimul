# Junta bootloader, particoes e aplicativo em merged.bin, a imagem de flash que o QEMU abre. Serve a qualquer chip.
Import("env")

import os
import subprocess


def merge(source, target, env):
    build = env.subst("$BUILD_DIR")
    board = env.BoardConfig()
    chip = board.get("build.mcu", "esp32")
    bootloader = "0x1000" if chip in ("esp32", "esp32s2") else "0x0"
    size = board.get("upload.flash_size", "4MB")
    esptool = os.path.join(env.PioPlatform().get_package_dir("tool-esptoolpy"), "esptool.py")
    images = []
    for offset, path in env.get("FLASH_EXTRA_IMAGES", []):
        images += [bootloader if os.path.basename(env.subst(path)) == "bootloader.bin" else offset, env.subst(path)]
    images += [env.subst("$ESP32_APP_OFFSET"), os.path.join(build, env.subst("${PROGNAME}.bin"))]
    subprocess.check_call([env.subst("$PYTHONEXE"), esptool, "--chip", chip, "merge_bin", "-o",
                           os.path.join(build, "merged.bin"), "--flash_mode", "dio", "--flash_freq", "40m",
                           "--flash_size", size, "--fill-flash-size", size] + images)


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", merge)
