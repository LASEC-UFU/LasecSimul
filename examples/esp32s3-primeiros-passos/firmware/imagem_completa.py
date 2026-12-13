# Depois de compilar, junta o bootloader, a tabela de particoes e o programa em primeiros-passos.bin, na pasta do
# projeto do LasecSimul: e' a imagem inteira da flash, a que o simulador usa.
Import("env")


def merge(source, target, env):
    images = [f'{offset} "{env.subst(path)}"' for offset, path in env.get("FLASH_EXTRA_IMAGES", [])]
    images.append(f'{env.subst("$ESP32_APP_OFFSET")} "{env.subst("$BUILD_DIR/${PROGNAME}.bin")}"')
    output = env.subst("$PROJECT_DIR/../primeiros-passos.bin")
    env.Execute(
        f'"$PYTHONEXE" "$OBJCOPY" --chip esp32s3 merge_bin --flash_mode dio --flash_freq 80m --flash_size 4MB '
        f'--fill-flash-size 4MB -o "{output}" ' + " ".join(images))


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", merge)
