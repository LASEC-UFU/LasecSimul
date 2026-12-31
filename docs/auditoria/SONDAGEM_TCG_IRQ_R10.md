# IRQ100k: sondar com TCG, restaurar e reexecutar foi rejeitado

Esta etapa testa na carga IRQ real uma alternativa ao previsor Thumb parcial:
descobrir a próxima fronteira executando o TCG dentro de um checkpoint,
restaurar o estado e executar novamente quando o Core aceitar a conclusão.
O [journal](JOURNAL_PRIMEIRA_ESCRITA_R10.md) também foi ensaiado nesse caminho.
Nenhum candidato foi habilitado no produto.

## Resultado e decisão

| Provedor | Backend | Referência, mediana | Candidato, mediana | Razão pareada candidato/referência |
|---|---|---:|---:|---:|
| v10 completo | exclusivo | 0,296911x | 0,153840x | 0,514698 |
| journal privado | exclusivo | 0,297337x | 0,165637x | 0,559236 |
| v10 completo | serviço | 0,306100x | 0,301145x | 0,983814 |
| journal privado | serviço | 0,308382x | 0,302502x | 0,970111 |

No exclusivo, o candidato ficou com aproximadamente metade da velocidade da
referência pareada. O journal não recuperou o custo adicional. Os dois
provedores foram ensaiados em campanhas distintas: esta tabela não é uma
comparação pareada direta entre DLLs. O serviço é controle sem sondagem;
o checkpoint atual não admite esse backend. Suas variações não demonstram
ganho nem extensão do suporte a coortes.

Foram 56 janelas medidas: sete pares alternados por backend e provedor,
100 ms virtuais de aquecimento e 100 ms medidos, 10.000 IRQs na janela,
CPU4, clock racional de 16 MHz e fator solicitado livre. Não houve profiling,
verificação profunda ou compilação concorrente com essas janelas. Os fontes
C++ usaram `/O2 /Ob2 /DNDEBUG`; não foi uma comparação Release versus Debug.

**Rejeitar sondagem com restauração obrigatória seguida de replay como
caminho de desempenho IRQ.** Preservar o oráculo e a evidência, mas não
ampliar essa estratégia para outras ISAs nem promover suas alterações.
O ganho local de checkpoint não substitui a medição do sistema integrado.
A execução normal precisa passar a reter o prefixo privado e resolvê-lo
uma única vez; replay deve ser recuperação de cancelamento/recusa.

## O que foi implementado

`native_frontier_probe.hpp` coordena uma sondagem síncrona no callback
settled do Scheduler. Abre o fence antes da CPU, obtém ticket e reserva de
acesso, emite o permit de CPU e abre checkpoint nativo. Executa quantums
de até 64 unidades com polling, limitado pelo orçamento do checkpoint.
O TCG para antes do primeiro efeito MMIO. O coordenador confere o contador,
observa invalidação e restaura CPU/RAM/clock antes de devolver a previsão.
Exceções mantêm a restauração obrigatória. O estado capturado pelo fence
sobrevive ao retorno excepcional; o contador de estatísticas não fica como
ponteiro emprestado num callback que possa sobreviver à chamada.

O driver experimental existente usa esse número de unidades para agendar
a execução na conclusão aceita. Não decodifica Thumb de novo no Core.
Recusas lembradas por PC só escolhem stepping unitário conservador. A
sondagem foi ligada apenas ao perfil exclusivo M4F da campanha fechada.
O provedor de produção e os fontes do Core não foram modificados.

Esta campanha é estática, com um MCU e observações de memória conhecidas.
O fence protege a descoberta síncrona; o número retornado não reserva
entradas durante o intervalo futuro. O ledger de entradas completo continua
recusando condições desconhecidas. Não há certificação de entrada assíncrona,
solver arbitrário, FPGA, CLP, DMA concorrente ou múltiplos consumidores de
RAM neste protótipo. Usá-lo num circuito geral exigiria justamente a nova
coordenação que falta; a comparação de desempenho não autoriza isso.

## Verificação

Nas execuções diagnósticas exclusivas, cada provedor registrou 20.018
tentativas: 20.017 checkpoints abertos e restaurados, uma recusa inicial
`-EBUSY`, 180.002 unidades privadas e 20.016 paradas pré-MMIO. Todas as
20.018 tentativas tiveram memória mapeada completa, 17 registradores,
contador lógico e cinco campos do clock iguais antes/depois. A recusa
também preservou o estado. O contador bruto de trabalho executado não
retrocede e não foi usado como oráculo de igualdade.

Além disso, nos pontos de aquecimento e encerramento, referência e candidato
coincidiram em RAM integral, 17 registradores, contador lógico e clock.
O trace completo de MMIO, incluindo instante, endereço, valor e largura,
também coincidiu. Esses snapshots não são uma comparação de todos os
registradores de todos os periféricos ou de cada instante intermediário.

O controle negativo acrescenta duas unidades à previsão após a primeira
fronteira. Nos dois provedores foi detectado: o MCU parou com status -105
após quatro ciclos e `checked MCU requires settled 32-bit module writes`.
A mensagem isolada pode cobrir instante/largura; aqui a mutação controlada
é a previsão que cruza I/O, e os demais inputs permanecem iguais. Os
clientes diagnósticos imprimem o log do MCU antes de reportar a falha.
Os dois controles terminaram com recursos nativos/RCU drenados.

As comparações finais totalizam 16 janelas funcionais, dois controles
negativos e 56 janelas de throughput. Diagnóstico profundo foi executado
antes dos controles e medições. Os builds privados recompilaram entrada,
componente simples/com trace e driver com o grafo completo do Main.
Não houve rebuild de objetos nativos nesta etapa: usou-se o v10 completo
já verificado e o journal derivado com closure/hashes verificados.

O Main inclui os dois headers pendentes de memória gerenciada, arquivados
como inputs. Esta é comparação de variantes desse grafo, não uma medição
direta do HEAD anterior sem essas mudanças. O coletor do PC permaneceu
ativo; seus dados não entram no pacote publicado.

## Contrato da próxima mudança: reter e resolver uma única execução

A API atual `commitSpeculationAt` só aceita o instante Core já vigente.
`processNextEventLocked` restaura automaticamente qualquer fence ao terminar
o callback. Alterar apenas o quantum ou impedir essa restauração removeria
garantias sem criar coordenação causal. A próxima implementação deve ligar
as seguintes condições, com o caminho atual como fallback:

1. **Participante reservado.** CPU e sua RAM precisam de domínio de acesso
   próprio, distinto do estado aceito dos periféricos que o Core continua
   simulando. Memória gerenciada, APIs de CPU, escritores DMA, comandos e
   observadores devem participar da invalidação antes de qualquer acesso.
   Ponteiros brutos e produtores desconhecidos impedem uma janela positiva.
2. **Janela causal.** Exigir cobertura de todos os produtores ativos e de
   cada observador do participante. O limite é o primeiro evento, incluindo
   quiet, deadline nativo, comando, consumidor de amostras ou observação.
   Uma declaração de entrada estável não autoriza omitir callbacks ou
   amostras de saída. Um limite empatado não passa à frente dos inputs FIFO.
3. **Handoff explícito do fence.** Adicionar uma transação dona que possa
   sobreviver ao callback somente após certificar essa janela. O estado
   CPU/RAM permanece privado até o rendezvous settled; o Core continua
   passando pelos seus hooks e instantes de amostragem normais. Nenhum hook
   pode ler RAM futura. Recusas/erros mantêm restauração e lifetime válidos.
4. **Resolução causal.** Executar TCG uma vez até a fronteira pré-MMIO e
   reter seu prefixo. Aceitar somente quando o Core já tiver aceitado o
   instante correspondente e drenado os inputs anteriores/empatados.
   Para instruções interrompidas com efeitos parciais, manter a certificação
   nativa de prefixo ou abort/replay conservador; não ampliar a gramática
   por suposição. MMIO fica para sua própria conclusão aceita.
   O orçamento também exige um frame nativo compacto e armazenamento
   reutilizável: copiar e restaurar estado interno no seu dono não precisa
   reconstruir um plano portátil a cada fronteira. Avaliar uma entrada
   agregada begin/run/receipt para reduzir travessias. Validar esse frame
   contra os oráculos existentes, preservando dados apontados, IRQ, timers,
   trabalho bruto e request-exit; não retirar verificações só para acelerar.
5. **Ingresso antecipado.** Uma IRQ, escrita DMA, observador ou comando que
   chegue antes do rendezvous deve cancelar antes de produzir efeito. O dono
   restaura e materializa o prefixo estritamente anterior ao novo instante
   antes de admitir a entrada. Nunca aplicar a entrada e só depois refazer
   CPU antiga sobre RAM já alterada. Request-exit e trabalho bruto sobrevivem.
6. **Aceite completo.** Comparar RAM, registradores, clock, MMIO e FIFO em
   toda fronteira visível, com chegadas antecipadas/empatadas, cancelamento,
   helpers e aliases. Controles devem detectar publicação de CPU antes do
   Core, observação de RAM futura, perda de cancelamento e I/O repetido.
   Só depois medir IRQ100k em exclusivo/serviço e os modos de velocidade.

O piloto inicial deve usar um domínio fechado real que possa demonstrar
essas condições. Ele não pode publicar estabilidade fictícia para fechar
os produtores desconhecidos do circuito atual. Perfil fechado/SDK e rebuild
nativo completo entram quando houver mudança final que mereça promoção.

O orçamento de 3x a 100 kHz continua sendo 3,33 µs reais por IRQ para todo o
trabalho. Ainda não foi atingido 1x ou 3x nesta carga. O contrato global
permanece: três segundos virtuais por segundo real a 3x, sem alterar as
frequências configuradas e sem perder eventos/amostras. FPGA/CLP/áudio/
gráficos, sete plataformas, fidelidade, lifecycle/soak/RSS e distribuição
continuam no escopo integral da auditoria, que permanece ativa.

## Evidência e reprodução

[Manifesto](execucao/r10-native-frontier-probe-v1/manifesto.json) e
[ZIP textual](execucao/r10-native-frontier-probe-v1/evidencias.zip):
152 entradas, SHA-256
`ea220d767f630349d5a341f181868fa93a98ac4cd068ed0f1b2a9790fee5746c`.
Incluem fontes privados exatos, comandos/recibos, snapshots, logs positivos
e negativos e medianas recalculadas. Não incluem DLL/OBJ, SDK, corpos de
fontes externos ou telemetria. Dependem do Main/provedores/fixture íntegros
identificados pelos recibos; não são pacote autossuficiente de distribuição.

```powershell
python -B engine/integration/qemu-static/build_irq_native_probe_experiment.py --core <main-report> --output <baseline-v2> --baseline
python -B engine/integration/qemu-static/build_irq_native_probe_experiment.py --core <main-report> --output <probe-v3>
python -B engine/integration/qemu-static/build_irq_native_probe_experiment.py --core <main-report> --output <probe-corrupt-v2> --corrupt-count
python -B engine/integration/qemu-static/test_irq_native_probe_campaign.py --experiment <workspace> --base <v10-report> --journal <journal-report> --reference <fixture-report> --output <workspace/campaign-v1>
python -B engine/integration/qemu-static/publish_irq_native_probe.py --experiment <workspace> --output <publicacao-nova>
```

O runner espera os três nomes de build mostrados dentro do workspace. Para
comparação individual, `test_irq_native_probe_experiment.py` aceita os
recibos explicitamente; `--functional-only --verify-probe` habilita somente
a verificação profunda. O runner completo termina diagnósticos e controles
antes de medir e executa um processo de cada vez. Diretórios devem ser novos;
usar Python sem `-O`. Os primeiros protótipos ficaram preservados no workspace,
mas o aceite e os números acima se referem aos três builds finais.
