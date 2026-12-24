# Provedor checked Xtensa no Core — R06

Etapa posterior: [serviço Xtensa reutilizável](XTENSA_SERVICO_CORE_R06.md)
retém o core entre firmwares e integra épocas no Scheduler. Os limites
abaixo descrevem o perfil exclusivo ensaiado nesta campanha histórica.

O perfil experimental `tcg-xtensa` v2 agora liga ELF estático LX6/LX7 ao
`CheckedCpuSession` e ao circuito real do Core. Usa o tradutor TCG existente,
o grafo próprio, mapas protegidos e execução na thread chamadora. A tabela
é opt-in por `LQEMU_WITH_TCG_XTENSA_CHECKED`; o build portátil conserva seu
registro anterior. O artefato experimental é `lqemu-cpu-xtensa.dll`.

## Contrato e limites

O perfil oferece **um core 0 e um boot nativo por processo**, com frequência
fixada pelo descritor (160 MHz LX6, 240 MHz LX7 no ensaio). Não é ainda o
serviço reutilizável, uma placa ESP32 completa ou aceite dos dois núcleos.
`create` copia descritor/callbacks sem inicializar a VM. `start` reivindica o
runtime, inicializa RCU e chama `qemu_init` numa máquina mínima própria,
sem dispositivos legados e sem criar thread de execução RR ou fibra.
O worker RCU nativo continua necessário.

Metadados/create/close podem ocorrer antes da ativação, com unload da DLL.
No perfil privado, o construtor RCU é adiado até `start`; a thread dona é
registrada e retirada explicitamente, antes de terminar. Após a ativação,
o módulo é fixado no Windows porque infraestrutura global QEMU/TCG/JIT e
o worker RCU permanecem até o fim do processo. Fechar CPU, mapas e buffers
**não demonstra unload ou reinício desse runtime**. Uma segunda ativação
retorna EBUSY. Falhas parciais de realize/attach continuam retidas, sem
rollback aceito; não liberar seus buffers enquanto close não confirmar.

A tabela contém reset, RAM/MMIO, execução limitada, pedido de saída,
IRQ externa, contadores, registradores GDB, debug de memória,
break/watchpoints e invalidação. Save/load retornam ENOTSUP preservando
saídas. Apenas pedido de saída admite outra thread; os demais controles
exigem a thread dona. O host exclui usuários do handle antes do close final.

## Relógio, WAITI e timer

O provedor exige o relógio racional privado, sem alterar variáveis de
ambiente do processo. A projeção compartilhada de relógio foi extraída
numa função pura: sete arquivos gerados ficaram byte a byte iguais aos
da receita anterior; idempotência e recusa de edição externa passaram.
O layout IcountMark é recomposto com seus dois consumidores nativos;
o harness rejeita dependência acidental do cabeçalho antigo.

Run publica o tempo concluído e despacha timers nativos. Idle avança até
o menor limite entre orçamento e deadline, conserva fase e não executa
instruções durante WAITI. Trabalho/saída pendente bloqueia avanço; timer
vencido pode ser despachado consumindo zero unidades. Alterar frequência
não faz parte desse perfil: set_hz retorna ENOTSUP.

O contador é de **unidades icount nativas**, não de ciclos físicos ou
instruções arquiteturais retiradas. Em particular, `update_ccompare` arma
`yield_needed`; o tradutor emite um TB EXCP_YIELD que consome uma unidade
sem avançar PC. Escrever CCOUNT também rearma comparadores e causa esse
yield. A primeira expectativa de timer ignorava isso e a borda de conclusão
do MMIO. Ela foi rejeitada; não houve alteração do tradutor para ajustar o
teste. O oráculo final deriva o deadline da sequência desmontada, do yield
nativo e da quantização do clock físico em 32.32 ns/CCOUNT em ns inteiros.

Na fixture própria, o deadline é 6.312 ns (LX6) ou 4.208 ns (LX7).
O acesso de saída termina na unidade 8; leitura/eco após IRQ terminam
nas unidades 1.011/1.012. Sem deslocamento de origem, o Core entrega
50/6.319/6.325 ns no LX6 e 34/4.213/4.217 ns no LX7. Esses resultados
não certificam latência de interrupção física dos chips.

## Evidência funcional

- 16 processos GCC/MSVC: carregador e sessão reais do Core, LX6/LX7,
  entrada par/ímpar e dono principal/secundário. Cada processo verifica
  metadados/create/close/unload em outra thread que termina antes do boot,
  break/watch, ELF/BSS, relógio exato, idle de 101 unidades, recusa de
  controle estrangeiro, saída assíncrona, buffers retirados e reboot recusado.
- 24 processos do Core completo: dois chips × seis fatores
  (1/1,5/2/2,5/3/Livre) × duas origens de tempo. ELF próprio arma CCOMPARE0,
  dorme em WAITI e recebe IRQ nativa. Leitura/eco passam pelo Scheduler,
  McuComponent e solver, com fonte 3,3 V e resistor de 1 kΩ. Timestamps
  coincidem com o oráculo e leases expiram após Stop.
- 280 processos de regressão do Core reconstruído: AVR GPIO/Timer0/clock/
  lógica/IPC, F411, áudio/captura e codificação IPC. A nova pasta reutilizou
  79 de 80 objetos comuns por hash; os builds aceitos não foram modificados.
- O teste do registro portátil passou em GCC e MSVC sem o opt-in Xtensa.
  As regressões nativas anteriores são vinculadas no manifesto da etapa.

O GPIO em `0x40000000` é adaptador de laboratório existente no teste do Core,
não o IP GPIO Espressif. Os seis fatores verificam a invariância do tempo
virtual neste circuito finito; não medem throughput sustentado, gráficos,
áudio Xtensa nem garantem que qualquer PC alcance 3x/Livre.

## Reprodução e pendências

`test_tcg_xtensa_run.py --owned-core --retire --direct-owner
--instance-manifest <cold-report> --checked-provider` gera a DLL em pasta
nova, reutilizando objetos da referência sem escrevê-los. `--build`,
`--toolchain` e `--output` são obrigatórios. Seu relatório é build-only;
o aceite funcional vem separadamente de `test_xtensa_checked.py` e
`test_xtensa_core.py`. Os argumentos completos, hashes e logs ficam em
[evidência textual](execucao/r06-xtensa-checked-core/manifesto.json).

O pacote não inclui ELF/DLL/ROM nem logs privados do PC. A receita ainda
depende da referência de desenvolvimento; distribuição reconstruível com
todos os fontes/notices continua um gate próprio. Permanecem abertos:
serviço/restart/unload/rollback, multicore simultâneo, boot ROM/Flash/ESP-IDF,
IPs reais, corpus de aplicações, bancada física, soak/RSS e desempenho.
IRQ100k ARM continua abaixo de tempo real; esta etapa não o otimiza.
Os demais chips e todos os gates globais da auditoria seguem ativos.
