# inproc: o QEMU executado pela thread de simulação do Core (P5)

Protótipo da etapa 4 do LQEMU ([docs/85](../../../docs/85-lqemu-etapas.md)). O QEMU vira uma DLL (`lqemu-<arq>.dll`) carregada no
processo do Core, e a vCPU roda como uma fibra do Windows na thread de simulação: onde o Core esperaria o QEMU, ele o executa.

**Serve para desenvolvimento e medição, não para distribuição.** O perfil P5 original tinha 36 fontes e 53 cabeçalhos
classificados como GPL-2.0-only e retenção de aproximadamente 143 MB por recarga. As substituições/exclusões e os hooks de
teardown posteriores têm inventários e medições próprios em docs/85. O inventário experimental profile-interfaces de
19/12 não aponta mais avisos simples gpl2-only/historical-gpl2; revisões, heranças, gerados e expressões/exceções ainda
precisam de resolução. A DLL continua carregada e o teardown integral não está aprovado. O processo separado continua o padrão.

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

## Saída cooperativa da vCPU em desenvolvimento

`../qemu-static/stage_fiber_exit.py` adiciona à worktree própria um pedido de
saída do laço da vCPU e a exportação opcional `lqemu_vcpu_prepare_stop`. Quando
essa exportação existe, o Core pede a saída e retoma a fibra na worker dona,
antes de pedir o shutdown do laço de E/S. A vCPU remove seu notifier RCU e seu
registro de leitor, limpa `current_cpu`, solta a BQL e retorna ao trampoline do
Core. O trampoline devolve o controle à fibra host: retornar diretamente de uma
entrada de fibra Windows encerraria a thread inteira.

`SimulationSession` encaminha a parada anterior à recarga e `stopMcuFirmware`
pela fila de comandos. O encerramento da sessão também para as MCUs pela fila
antes de encerrar a worker, deixando o restante do teardown depois do join.
As DLLs anteriores, sem a exportação, mantêm o caminho de compatibilidade.

`benchmarks/lib/stm32-fiber-exit.mjs` confere carga sem primeira instrução,
seis recargas, parada em pausa/execução e parada final da sessão pausada. Exige
o marcador real de remoção do leitor RCU e criação/saída na mesma thread dona.
`../qemu-static/verify_fiber_exit.py` cruza esse resultado, Core/DLL, inventário
e a campanha de 56 execuções. Evidência em
`../qemu-static/results/2026-12-17-fiber-exit.json`.

**O módulo ainda fica carregado.** Essa saída não encerra a thread RCU de
callbacks, não libera a região TCG nem todos os recursos do chip e não aprova
`FreeLibrary`. A medição anterior de retenção de memória permanece um problema
aberto; o teste de saída não demonstra redução da memória privada por recarga.

## Drenagem experimental da thread RCU de callbacks

O passo seguinte em `../qemu-static/stage_rcu_exit.py` compõe os hooks de saída
da fibra com a correção de propriedade do leitor RCU: o construtor da DLL roda
na thread de IPC que chama `LoadLibrary`, mas `lqemu_main` roda em outra thread.
`lqemu_set_fiber`, chamado pela mesma thread que carregou a DLL, remove o leitor
do loader; a entrada principal registra seu próprio leitor e o remove ao retornar.
Uma marca TLS confere registro/remoção balanceados.

`LASECSIMUL_LQEMU_RCU_STOP=1` habilita a drenagem/junção no final da entrada
principal, depois de a vCPU sair ou quando nunca chegou a executar. Recusa a
junção se houver outros leitores registrados, libera a BQL durante o join e
drena callbacks enfileirados pelos próprios callbacks antes de sair. Um produtor
tardio depois do join é tratado como erro de lifecycle, em vez de deixar trabalho
numa fila sem consumidor. O modo padrão mantém a thread de callbacks viva.

`LASECSIMUL_LQEMU_RCU_SELFTEST=1`, junto da opção anterior, injeta quatro cadeias
de 32 callbacks no início da drenagem. O teste exige os 128 completados antes
do join. O fixture de seis recargas passou em 31 verificações; a candidata com
a opção desligada passou nas 17 verificações normais. Evidência em
`../qemu-static/results/2026-12-17-rcu-exit.json`.

Isso **não torna seguro descarregar o módulo**: RAM, TCG, dispositivos, callbacks
de saída do processo e outros recursos ainda precisam de encerramento integral.
O teste não demonstra redução da memória por recarga nem ausência de todos os
possíveis produtores tardios. Por isso a junção continua experimental e desligada
por padrão, sem promoção de binários.

## Liberação experimental do cache executável TCG

`../qemu-static/stage_tcg_exit.py` compõe os hooks anteriores com a invalidação
final das traduções e a liberação do cache. Requer ambas as opções
`LASECSIMUL_LQEMU_RCU_STOP=1` e `LASECSIMUL_LQEMU_TCG_RELEASE=1`; ambas continuam
desligadas por padrão. Pedir apenas liberação TCG não libera o cache.

Depois de os vCPUs ficarem quiescentes e a verificação de leitores RCU passar,
o caminho limpa caches de saltos, hash/tabelas de traduções e árvores de regiões.
A drenagem RCU conclui as liberações diferidas. Só depois da junção são retirados
os metadados JIT da interface do depurador e liberada com `VirtualFree` a reserva
executável Windows. As árvores vazias e referências de código nos contextos são
limpas; os próprios contextos/CPU/dispositivos ainda não são todos destruídos.

`stm32-library-memory.mjs` mede bytes privados do Core antes/depois de parar cada
instância, mantendo o mesmo processo nas cinco partidas. No perfil medido, cada
parada liberou 134.217.728 bytes de cache. Após cinco instâncias paradas, a privada
foi 773.992.448 bytes na referência e 100.540.416 bytes na candidata (738,1 e
95,9 MiB). O crescimento entre a primeira e a quinta parada caiu de 579,6 para
65,9 MiB; a contagem de threads da candidata ficou em seis. Esses números são
da campanha registrada, não uma garantia geral de consumo.

O residual continua crescendo e o módulo continua carregado. O resultado não
aprova `FreeLibrary` ou encerramento integral; hooks de saída e produtores
tardios, RAM, dispositivos e outros recursos ainda precisam ser tratados.
Evidência em `../qemu-static/results/2026-12-17-tcg-exit.json`.
# Retirada experimental das tabelas TCG por CPU

O complemento `../qemu-static/stage_cpu_tcg_exit.py` retira TLBs e cache de saltos
antes da drenagem RCU. Exige as três opções `LASECSIMUL_LQEMU_CPU_TCG_RELEASE=1`,
`LASECSIMUL_LQEMU_RCU_STOP=1` e `LASECSIMUL_LQEMU_TCG_RELEASE=1`.
Os modos permanecem experimentais e desligados por padrão. A campanha verificou
55 condições de lifecycle, 56 execuções diferenciais e a matriz de dependências.
Após cinco partidas paradas, a privada ficou em 53,4 MiB contra 92,6 MiB da
referência que já libera código executável. Ainda há crescimento residual e o
módulo permanece carregado. Evidência em
`../qemu-static/results/2026-12-17-cpu-tcg-exit.json`.

## Junção da thread principal no Core

O Core guarda a thread de `lqemu_main` e só libera a instância depois de
esperar seu handle nativo e fazer join. O indicador de retorno da entrada não
prova que os destrutores TLS do Windows terminaram. A espera usa o prazo
restante de stop; timeout mantém a instância reservada. O fallback do destrutor
conserva o módulo carregado e o estado compartilhado de uma thread ainda viva.

`core/test/core/mcu/InprocLifecycleFake.cpp` bloqueia o destrutor TLS em um
evento para provar timeout antes da liberação e sucesso depois dela. Ela é
dependência de qemu_process_manager_test no Windows e fica em
`core/build/inproc-test/<config>/lqemu-probe.dll`, fora dos binários do produto.

O projeto `thread-test-reference/CMakeLists.txt` permite compilar o teste atual
com o componente Core anterior: configure LQEMU_LEGACY_SOURCE com o caminho
absoluto dos bytes extraídos de `987a28878:core/src/mcu/qemu/QemuProcessManager.cpp`
e LQEMU_FAKE_DLL_DIR com a pasta da DLL de teste. Preserve os bytes do fonte;
redirecionamento UTF-16 do PowerShell não serve para essa extração.
`../qemu-static/test_main_thread_lifecycle.py --help` descreve os artefatos
necessários para reexecutar o teste atual e o negativo e vincular as recargas
reais ao Core/aceite por hash. A referência negativa falha com a mensagem de
parada prematura; não é teste de um produtor QEMU antigo completo.

`stm32-fiber-exit.mjs --expect-main-thread-join 1` exige oito junções com seis
recargas, incluindo carga sem execução e parada final pausada. Resultado em
`../qemu-static/results/2026-12-19-main-join.json`; contratos adicionais em
`../../benchmarks/results/2026-12-19-main-join-thread-contracts.json`.
Não é autorização para FreeLibrary ou comprovação de todos os recursos liberados.
