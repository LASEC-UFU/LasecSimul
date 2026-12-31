# Retenção combinada na IRQ100k — R10

## Decisão e resultado

A retenção funcional foi ligada ao driver privado do Core no circuito estático de
IRQ100k. A combinação atual **não deve ser promovida**: ficou em **0,050450x**,
razão pareada **0,171524** contra stepping no mesmo grafo/provedor. A referência
ficou próxima de 0,29x. O objetivo de 3x permanece aberto.

Foram combinados frame compacto, journal de primeira escrita, execução real
retida sem replay, invalidação por backing/página e buffers/frame reutilizáveis.
O ganho entre medianas dos dois últimos candidatos foi cerca de 5,17 vezes,
mas essa comparação entre campanhas não é uma razão pareada entre candidatos.
O resultado integrado continua aproximadamente 5,8 vezes mais lento que sua
referência pareada. Ganhos locais não aprovam o produto.

| Candidato privado | IRQ exclusivo, mediana | Razão pareada contra stepping | Serviço de controle |
|---|---:|---:|---:|
| Retido com cópias integrais e flush global | 0,008603x | 0,029200 | 0,301138x |
| Escrita por páginas alteradas e invalidação seletiva | 0,009767x | 0,033585 | 0,300829x |
| Mais pool de buffers e frame | 0,050450x | 0,171524 | 0,304023x |

Cada campanha terminou quatro processos funcionais antes de 28 janelas medidas:
sete pares por backend, ordem alternada, 100 ms virtuais de aquecimento e 100 ms
medidos, 10 mil IRQs por janela. Total: 84 janelas medidas, sempre em modo livre,
owner no processador lógico 4, sem compilação ou profiling concorrente. Serviço
não instala o coordenador experimental e serve de controle. Afinidade e shutdown
foram verificados. O coletor do PC permaneceu ativo, sem publicar telemetria.

A referência usa o mesmo Main e o mesmo provedor de cada candidato. O grafo Main
inclui os dois headers pendentes de memória gerenciada arquivados nos pacotes.
Não é comparação direta com HEAD sem essas mudanças nem nova certificação do
artefato v10 distribuído. O caminho de produção não foi alterado.

## O que os testes encontraram e corrigiram

O primeiro piloto falhou corretamente ao aplicar um resultado depois de uma IRQ
pendente do adaptador ser publicada por beforeRun. A ordem foi corrigida para
publicar as entradas já aceitas antes de capturar o prefixo. A tentativa anterior,
logs e fontes gerados foram preservados; ela não recebeu aceite funcional.

Uma versão seguinte fez 220.006 sondagens e reteve somente dois blocos iniciais:
descartava o resultado que terminava em WFI, justamente o trecho recorrente do
tratador. A versão final admite a parada SLEEP completa, conservando CPU/RAM/
clock/halt, e lembra endereços recusados somente para escolher stepping normal.
O piloto final aplicou cerca de 20 mil blocos e 180 mil unidades nos 200 ms
virtuais de uma execução completa. APPLY não acrescenta trabalho bruto TCG.

RAM completa, 17 registradores, contadores, clock racional em warm/end e todas
as linhas MMIO coincidiram nos backends exclusivo e serviço. O recibo final do
bloco é contabilizado pelo driver sem repetir as instruções. A fronteira considera
todos os eventos enfileirados, incluindo quiet, e o deadline nativo antes de
executar a sondagem. O prefixo pré-MMIO mantém a certificação existente.

A invalidação seletiva escreve somente páginas cujo conteúdo futuro difere da
origem e percorre todos os aliases de backing, inclusive somente leitura com
execução. O teste SMC prepara uma tradução para bytes antigos em um checkpoint
secundário de leitura depois de SEAL; após APPLY, executar pelo alias precisa
enxergar os novos bytes. O mutante sem invalidação é detectado.

Duas campanhas nativas, antes/depois do pool, passaram **51 processos funcionais e
três controles negativos cada**, em 12/16/168 MHz, comparando também o snapshot
público inteiro. Incluem FPU, SMC, MMIO, descarte, request-exit, chamadas antecipadas/
estrangeiras e recusa por RAM/código/IRQ/reset/frequência alterados. Os controles
removem isoladamente tempo, checagem de bytes ou invalidação de código.

O pool reutiliza buffers somente com mapa, regiões, hosts, RAMBlocks, endereços,
tamanhos e permissões idênticos. Mudança reconstrói a reserva. O frame TLS é
reinicializado antes de captura; RELEASE libera os buffers. Close continua
recusando enquanto existir cápsula pendente. Isso não constitui soak/RSS ou
certificação geral de lifecycle.

## Diagnóstico do custo restante

Foi construído um DLL separado com relógio monotônico de timestamps em microssegundos,
instrumentando somente fases do dono. Quatro processos funcionais repetiram
RAM/registradores/clock/MMIO, sem janelas de throughput. As médias abaixo vêm de
20.001 chamadas de cada fase no candidato exclusivo; **não são tempos completos
por IRQ nem fatores de velocidade desse DLL instrumentado**.

| Fase nativa instrumentada | Média por chamada |
|---|---:|
| Captura do frame futuro | 0,34 µs |
| Captura dos backings futuros, com pool | 35,82 µs |
| Abort/restauração do checkpoint | 15,14 µs |
| Cópia da origem e comparação de páginas | 40,60 µs |
| Captura do frame atual para conferir origem | 0,45 µs |
| Conferência de todos os bytes de origem | 57,84 µs |
| Escrita/invalidação seletiva | 1,48 µs |

Captura de memória + cópia da origem + checagem de bytes somaram **88,5% das fases
instrumentadas**. Esse percentual não cobre todo o custo de IRQ/Core/TCG. O abort,
sozinho, já excede o orçamento total de 3,33 µs por IRQ a 3x. O frame compacto e
a aplicação seletiva são pequenos nessa decomposição; as cópias integrais e o
rollback obrigatório no caminho normal precisam sair do desenho de desempenho.

A hipótese inicial de flush global dominante foi enfraquecida pela comparação
A/B: removê-lo não resolveu a regressão. Reutilização combinada ajudou bastante,
mas não compensou a captura/conferência integral. Não continuar atribuindo toda
a regressão à cache nem otimizar consultas isoladas como caminho para 3x.

## Limites do piloto

É um circuito estático com um MCU e adaptador de timer, não uma reserva geral de
produtores/observadores. O resultado é descartado no encerramento. Ingresso
antecipado inesperado faz o piloto falhar explicitamente: ele não aplica a entrada
e depois tenta refazer CPU antiga sobre RAM alterada. Recuperação causal geral,
DMA concorrente, comandos/observadores dinâmicos e coortes não estão implementados.

O argumento acceptedOwnPs continua sendo fornecido pelo chamador; a integração
privada deriva-o de nowNs/origin, mas isso não certifica uma lease geral. Nenhum
gate global foi removido, nenhum produtor desconhecido ganhou estabilidade fictícia
e nenhum quantum de produção foi ampliado. A operação agregada anterior permanece
uma peça disponível; ainda falta fundi-la ao novo coordenador causal.

## Próxima arquitetura combinada: execução privada viva e publicação de deltas

A evidência rejeita copiar o futuro inteiro e obrigatoriamente abortar todo bloco.
O próximo piloto deve separar explicitamente duas visões de memória:

1. **Aceita pelo Core:** backing visível a periféricos, DMA, gráficos e depurador,
   com versão e protocolo de posse. Toda mutação invalida a reserva antes do efeito.
2. **Privada do executor:** CPU e backing que o TCG pode adiantar até a primeira
   fronteira certificada. Journal canônico registra somente páginas tocadas.
   Não mapear essa RAM futura como o buffer aceito compartilhado.
3. **Caminho normal:** manter CPU/RAM futuras vivas; no rendezvous settled, validar
   versões e publicar os deltas uma vez, sem snapshot integral, nova execução ou
   abort/restauração CPU/TLB. Pool e frame compacto continuam disponíveis.
4. **Cancelamento:** quando houver entrada/observação antecipada, restaurar o
   journal/frame e materializar o prefixo anterior ao novo instante antes de
   admitir a mutação. Rollback torna-se recuperação, não trabalho de todo bloco.
5. **Coordenação:** handoff da reserva por participante através do callback,
   cobrindo produtores e observadores reais, timers, quiet/loud, comandos e
   consumidores. Empates preservam FIFO. APIs de CPU e acessos de memória devem
   participar da reserva; ponteiros brutos desconhecidos obrigam fallback.
6. **Travessia:** fundir begin/run/receipt/resolução em uma entrada do dono e
   retornar ao Core nas fronteiras reais. Não reintroduzir consultas de contador/
   idle/registradores nem agendamento por instrução no caminho rápido.

Antes de habilitar: provar as duas visões, alterações de código/aliases/helpers,
FPU/NVIC, DMA/reset, entradas antecipadas/empatadas, leitura aceita, cancelamento,
falhas recuperáveis e fechamento. Só depois medir IRQ100k exclusivo/serviço. Se
o custo de MMIO/settle continuar dominante, integrar mais a coordenação com o dono
dos modelos de periféricos, preservando os mesmos instantes virtuais.

O contrato segue global: 1 segundo real = 3 segundos virtuais a 3x, frequências
configuradas preservadas, modos 1/1,5/2/2,5/3/livre para MCU/FPGA/CLP/áudio/gráficos,
sem perder amostras/eventos. Sete plataformas/fidelidade, lifecycle/soak/RSS e
SDK/fontes/notices/CI/distribuição continuam abertos. Meta integral ativa.

## Evidências

- [IRQ com flush global](execucao/r10-irq-retained-full-flush-v1/manifesto.json):
  128 entradas, SHA-256 `67faee443a791f35b57e18e156d9bd130255d191a47ff86b03c6410863e755e6`.
- [IRQ com invalidação seletiva](execucao/r10-irq-retained-selective-v1/manifesto.json):
  128 entradas, SHA-256 `7e6c7e45e90782b5125bfc8be6a9aaea5037d4ae2842ebc88e9177462d3d9cc5`.
- [IRQ com pool](execucao/r10-irq-retained-pooled-v1/manifesto.json):
  128 entradas, SHA-256 `63ee898c80b50d182c09ebc20258d7d5901bd49c7fba096ee218d1b92c08a821`.
- [Nativo seletivo](execucao/r10-retained-block-v3/manifesto.json):
  232 entradas, SHA-256 `db843c3036fbc49830e1298b9318c339b1f432ba7b508504ebaf1c14bd3a5f3c`.
- [Nativo com pool](execucao/r10-retained-block-v4/manifesto.json):
  232 entradas, SHA-256 `26d324d620c5e6774397cb9cc5d1da1d28e1dfa7518757ee5ad50e601fd9984c`.
- [Diagnóstico por fase](execucao/r10-retained-owner-profile-v2/manifesto.json):
  40 entradas, SHA-256 `3c36046cc1e2a69ddc07bf4d2bbc10d9694ad53596755e021e54d3d817b49fc9`.

Pacotes textuais conservam fontes próprios exatos, fontes gerados dos clientes,
comandos, recibos, logs e estados. Não incluem DLL/OBJ, SDK/corpos de fontes externos
ou logPC.csv. São evidência dependente dos inputs identificados, não distribuição
autossuficiente. Três unidades recompiladas por variante sobre 719 objetos do pai
compacto; 205 exports/ordinais preservados e uma entrada privada 206.

## Reprodução do candidato final

Usar diretórios novos, Python sem -O e os recibos íntegros do Main/pai compacto.
O baseline pode ser construído pelo mesmo builder com --baseline.

```powershell
python -B engine/integration/qemu-static/prepare_retained_block.py --compact <compact-report> --output <workspace/source-v5>
python -B engine/integration/qemu-static/build_private_native.py --native <workspace/source-v5/parent-native.json> --plan <workspace/source-v5/plan.json> --output <workspace/native-v5>
python -B engine/integration/qemu-static/build_current_checkpoint_clients.py --retained --core <main-report> --reuse <clientes-anteriores/report.json> --output <workspace/clients-v5>
python -B engine/integration/qemu-static/test_retained_block.py --experiment <workspace> --descriptor <descriptor> --output <workspace/campaign-v6>
python -B engine/integration/qemu-static/build_irq_retained_experiment.py --core <main-report> --output <workspace/irq-candidate-v3>
python -B engine/integration/qemu-static/test_irq_retained_experiment.py --build <workspace/irq-candidate-v3/report.json> --baseline <baseline-report> --reference <fixture-report> --provider <workspace/native-v5/fast/provider.dll> --output <workspace/irq-campaign-v5>
python -B engine/integration/qemu-static/prepare_retained_profile.py --source <workspace/source-v5> --output <workspace/profile-source-v2>
python -B engine/integration/qemu-static/build_private_native.py --native <workspace/source-v5/parent-native.json> --plan <workspace/profile-source-v2/plan.json> --output <workspace/profile-native-v2>
python -B engine/integration/qemu-static/test_irq_retained_experiment.py --build <candidate-report> --baseline <baseline-report> --reference <fixture-report> --provider <profile-provider> --output <workspace/profile-campaign-v1> --functional-only
```

Os publicadores verificam os recibos e recalculam as estatísticas. Para os testes
anteriores, usar os fontes exatos dentro dos respectivos ZIPs; o preparo corrente
já inclui pool e não reproduz por si o comportamento com alocações por bloco.
