# inproc: o QEMU executado pela thread de simulação do Core (P5)

Protótipo da etapa 4 do LQEMU ([docs/85](../../../docs/85-lqemu-etapas.md)). O QEMU vira uma DLL (`lqemu-<arq>.dll`) carregada no
processo do Core, e a vCPU roda como uma fibra do Windows na thread de simulação: onde o Core esperaria o QEMU, ele o executa.

**Serve para desenvolvimento e medição, não para distribuição.** A DLL contém 36 fontes e 53 cabeçalhos do QEMU efetivamente
GPL-2.0-only (a validação está no docs/85), e o Core é GPL-3.0-or-later; carregados juntos, eles formam um só programa. O modo
também deixa ~143 MB reservados a cada recarga (o QEMU não se descarrega). O processo separado continua o padrão.

## O que tem aqui

| Arquivo | Para quê |
|---|---|
| `qemu-p5-inproc.patch` | As mudanças no QEMU, sobre o fonte da etapa 3 (os patches oficiais de `devices/qemu-esp32` com P1, P2 e P3) |
| `mkdll.py` | Liga os objetos do `qemu-system-<arq>.exe` de uma compilação como DLL, com `system/lqemu-dll.c` |
| `host_test.c` | Roda a DLL em modo fibra sem o Core (para isolar um problema do QEMU) |
| `reload-leak.mjs` | Recarrega uma placa STM32 N vezes no mesmo Core e mede a memória a cada recarga |
| `licencas2.py`, `cabecalhos.py` | A licença efetiva de cada fonte e de cada cabeçalho que de fato entrou na DLL (pelo mapa do ligador e pelo `ninja -t deps`) |

O lado do Core está em `core/src/mcu/qemu/QemuProcessManager.cpp` (`QemuProcessManager::Inproc`), `Scheduler::artifactAnsweredSoon`
(`ArtifactPort::drive`) e `McuComponent::driveArtifact`.

## Como compilar a biblioteca (Windows, MSYS2 UCRT64)

1. O fonte: `python scripts/qemu.py prepare <pasta>` e, nele, `git apply engine/integration/inproc/qemu-p5-inproc.patch`.
2. Uma compilação autocontida (a glib dentro da DLL, para que cada cópia carregada tenha o seu estado), numa pasta ao lado do fonte:

   ```
   ../src/configure --target-list=arm-softmmu --enable-tcg --enable-system --enable-stack-protector --enable-avx2 --disable-werror \
     --disable-qom-cast-debug --without-default-devices --with-devices-arm=lasecsimul --enable-debug-info --prefix=C:/qemu --static \
     '--extra-cflags=-ftrivial-auto-var-init=uninitialized -fzero-call-used-regs=skip -DLQEMU_LIBRARY' \
     --disable-gtk --disable-sdl --disable-sdl-image --disable-curl --disable-gnutls --disable-nettle --disable-gcrypt --disable-libssh \
     --disable-vnc --disable-opengl --disable-curses --disable-png --disable-snappy --disable-lzo --disable-bzip2 --disable-zstd \
     --disable-libusb --disable-usb-redir --disable-spice --disable-tools --disable-docs --disable-guest-agent --disable-capstone \
     --disable-dbus-display --disable-iconv --disable-gettext --disable-vte --disable-virglrenderer --disable-dsound --disable-pa \
     --disable-jack --disable-sndio --disable-pipewire --disable-alsa --disable-oss --disable-xkbcommon --disable-smartcard \
     --disable-u2f --disable-whpx --disable-tpm --disable-gio --disable-keyring
   ```

   O `slirp` fica ligado: desligado, um patch nosso do `meson.build` (o `declare_dependency` da compilação estática) o dá como
   encontrado e a compilação para em `net/slirp.c`. Para reconfigurar no MSYS2, `MSYS2_ARG_CONV_EXCL='*'` e `-Dprefix=C:/qemu`
   (senão o prefixo vira `/qemu`).
3. `ninja -j6 -l24 qemu-system-arm.exe` e, com o Python do MSYS2 (`/usr/bin/python3`, o `shell=True` dele é o `sh`):
   `python3 engine/integration/inproc/mkdll.py <pasta da compilação> qemu-system-arm.exe lqemu-arm.dll <fonte>/system/lqemu-dll.c`.
4. A `lqemu-arm.dll` vai ao lado do `qemu-system-arm.exe` que o Core usa. `objdump -p` deve mostrar só DLLs do Windows.

## Como usar

- `LASECSIMUL_QEMU_INPROC=fiber` no ambiente do Core: o primeiro MCU cuja arquitetura tem a biblioteca roda dentro do Core; os
  outros, e as arquiteturas sem biblioteca, em processo separado como sempre.
- `LASECSIMUL_LQEMU_TRACE=1`: cada passo da vida do QEMU de dentro no stderr do Core (`[LQEMU_HOST]`).
- Os benchmarks: `node engine/benchmarks/run.mjs --suite realtime,idle --a <pasta> --b <pasta> --env-b LASECSIMUL_QEMU_INPROC=fiber`.
- O aceite: `LASECSIMUL_QEMU_INPROC=fiber python scripts/qemu.py test <cópia da compilação oficial com a DLL>/qemu-system-xtensa.exe`
  (a cópia como irmã de `build/qemu/windows/dist`, para os testes de modelos acharem as compilações).
