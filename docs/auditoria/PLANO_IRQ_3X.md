# Prioridade: IRQ100k de aproximadamente 0,3x para 3,0x

O recibo de ciclos foi recompilado no Core atual. Em 28 pares sem profiling, com o baseline e candidato ligados a ordem identica de objetos, 100 kHz e 50.000 IRQs por janela, a mediana foi 0,289085x no baseline e 0,290486x no candidato; razao pareada 1,006929x, com 17/28 pares favoraveis. O intervalo bootstrap de 95% (0,991648x a 1,036854x) inclui ausencia de efeito. A reducao de uma consulta nativa por pump esta confirmada por codigo, mas nao ha ganho de throughput causal estabelecido. RAM completa de 128 KiB igual nas fronteiras medidas. Evidencia em [CACHE_CICLOS_SESSAO_R10.md](CACHE_CICLOS_SESSAO_R10.md).

O servico multicore nao usa o cache. A liberacao dos leases passa depois da drenagem da owner-task; uma nova tentativa apos falha parcial continua terminal. O lifecycle permanece aberto. O proximo ganho deve vir de reduzir trabalho por IRQ na fronteira CPU/periferico e suas entradas/agendamentos, com trace e equivalencia antes do benchmark.

### Instrumentação de custo por despacho (R17, 2027-01-01)

O caminho checked agora pode medir, somente com o profiling do Scheduler
habilitado, quantidade e duração acumulada das chamadas nativas `run()`; no
caminho de admissão discreta também mede o tempo extra de configurar e fechar
a admissão. O benchmark exporta esses valores como `nativeProfile`, mantendo
profiling desligado nas janelas de vazão. A instrumentação fica no
`CheckedCpuScheduler`, portanto pode orientar ARM, Xtensa, AVR e SAM3X que
usam esse executor. Ela não mede FPGA/PLC nem consumidores de áudio/gráficos,
e não executa lote futuro ou remove checkpoint.

O host checked e o cliente de benchmark foram compilados e o perfil ao vivo
passou com a DLL v2 e os artefatos R12. Na janela medida de 500 ms virtuais,
houve **600.000 chamadas nativas**, **8.000.000 ciclos**, **600.000 instrucoes**
e nenhuma chamada vazia ou retry: exatamente uma instrucao por chamada nesta
carga. As chamadas somaram **778,430 ms**; settleNs foi 95,465 ms. A CPU do
processo somou 2,359375 s. Uma unica execucao sem profiling fez os mesmos
50.000 IRQs em 1,985124 s (**0,251873x**), contra 2,465252 s/0,202819x
instrumentada. Nao e comparacao pareada: profiling e variacao do host impedem
atribuir causalmente a diferenca. Logs, comandos e hashes estao em
[R17](execucao/r17-native-dispatch-profile/README.md). O dado aponta a chamada
unitaria como limite mensuravel, mas nao autoriza lote futuro nem fecha gates
de equivalencia temporal global.

[MMIO concluído no domínio](MMIO_DOMINIO_R10.md): **1,692973x** e **5,102399**
pareado sobre o Core, no fixture fechado. Ganho direto de 19,06% ao retirar a
saída MMIO intermediária; uma chamada run por IRQ. IRQ/novo deadline, laço
ocupado, snapshot integral, BusFault e compatibilidade foram verificados.
Restam cerca de 1,8 vez de throughput até 3x, além da reserva, rollback e
publicação correta no produto. Medir idle/IRQ/modelos/entrada nativa antes da
próxima mudança. A auditoria integral permanece aberta.

[Nova prova de domínio CPU/timer](DOMINIO_CPU_TIMER_R10.md): **1,423660x**,
**4,306719** pareado sobre o Core no circuito fechado. Mesmos modelos reais,
frequência, firmware e timestamps; snapshot integral/BusFault/controles/regressão
verificados. Ainda faltam cerca de 2,1 vezes para 3x e a integração do domínio
com reserva, rollback e observadores reais. Próximo experimento combina MMIO
possuído, IRQ e retração do grant, reduzindo as duas saídas `run` por IRQ.

[Recibo de estado aceito implementado e medido](ESTADO_ACEITO_IRQ_R10.md):
0,330050x / razão pareada 1,023830; controle variou 4,59%. Reduzir as consultas
externas não bastou. Não expandir o cache como solução para 3x: o próximo
experimento deve reunir CPU e periféricos até uma fronteira externa comprovada,
diminuindo entradas TCG e agendamentos por IRQ. Metadados/fallback, recuperação,
três controles e 48 regressões passaram; retomada após saída isolada segue aberta.

[Perfil nativo da composição amortizada](PERFIL_NATIVO_IRQ_R10.md): seis
processos diagnósticos passaram; 220.033 de 340.091 despachos em 200 ms virtuais
são consultas de registrador/espera/contador (64,7%). Restam 80.038 entradas TCG.
Próximo experimento: recibo de estado aceito com validade explícita, combinado
com redução das passagens unitárias e reserva dos produtores. Não houve novo
benchmark: o diagnóstico não altera o resultado 0,342118x da etapa anterior.
3x e a auditoria integral seguem abertos.

[Redução dos blocos curtos](BLOCOS_AMORTIZADOS_IRQ_R10.md): exigir ao menos quatro
unidades conservadas reduziu os blocos de 40.000 para **19.999** e as aberturas
de checkpoint de 40.015 para 20.021. Comparação direta: **1,161691** pareado,
**0,342118x**; sem perdas de estado/MMIO. Certificação nativa de STR16 separada
da origem, contexto reutilizado e preservação da síndrome de I/O compõem o
piloto; 48 regressões v1 e recuperação dentro da IRQ verificadas. Não promover
o limiar como regra universal ou declarar 3x: reserva geral, outras plataformas
e os demais gates permanecem pendentes.

[Despertar IRQ e prefixo nativo](GARGALO_DESPERTAR_IRQ_R10.md): os três passos
recorrentes são entrada da IRQ, MOVS antes do acesso e STR/MMIO. Abrir o bloco
já no despertar alcançou duas unidades, mas a validação nativa recusou o prefixo.
As execuções unitárias não caíram. Não promover a alteração isolada nem remover
proteções para obter um número: combinar certificação nativa da fronteira,
reserva causal e redução das passagens, com oráculos e controles. Sem benchmark
nesta etapa; 0,328767x continua resultado da campanha anterior, não do diagnóstico.

Última validação: [falha pré-evento tratada](FALHA_PRE_EVENTO_R10.md), Main atual,
sete CTests e controle nativo com saída limpa. IRQ100k **0,328767x**, razão pareada
**1,114212**, 28 janelas; serviço de controle 0,302313x / 0,992931. Não se atribui
ganho de throughput ao tratamento de erro. Meta 3x continua aberta; investigar
execuções unitárias/consultas/agendamentos em conjunto é o próximo trabalho.

Composição mais recente: [runtime gerenciado vivo](RUNTIME_GERENCIADO_VIVO_R10.md).
Backings aceito/privado, publicação esparsa, contador agregado, ingresso
versionado e recuperação automática foram ligados no runtime real privado.
Resultado: **0,326980x**, ganho pareado de **10,25%**, 28 janelas; equivalência
RAM/registradores/clock/MMIO, entrada tardia zero/positiva e controle sem replay.
Sem promoção. Restam cerca de 9,17 vezes de throughput até 3x nessa carga.
Investigar em conjunto as execuções unitárias, consultas e agendamentos restantes;
não atribuir o ganho de uma composição a cada peça isoladamente. Meta ativa.

Esta decisão prioriza desempenho por solicitação do usuário. Suspender a
expansão funcional que não ajude a escolher ou validar a arquitetura rápida.
As mudanças de compartilhamento gerenciado ainda não commitadas ficam
preservadas enquanto o experimento decide o caminho. A auditoria integral
permanece ativa; 3x ainda é objetivo, não resultado.

Atualização experimental: [previsão sem efeitos + recibo agregado](FRONTEIRA_IRQ_RECIBO_R10.md)
alcançou 0,357394x, cerca de +21,5% em pares contra a referência, com RAM e
MMIO equivalentes no fixture fechado. Continua abaixo do gate de 1x. Não
promover o planejador parcial; aproveitar o recibo no próximo executor.

## Meta verificável

Contrato confirmado pelo usuário: um segundo real representa três segundos
virtuais, preservando as frequências configuradas. O fator não modifica
osciladores, PLLs ou taxas internas dos periféricos no tempo virtual.

O requisito é global para LasecSimul: LQEMU/ESP32, FPGA, CLP e demais
componentes usam a mesma escala temporal. A seleção deve oferecer 1,00x,
1,50x, 2,00x, 2,50x e 3,00x, além do modo livre, limitado pela capacidade
do computador. Nenhuma opção garante desempenho acima do que o host suporta.
O fator solicitado e o fator efetivamente atingido devem ser distinguíveis.
Cinco minutos virtuais levam 1 minuto e 40 segundos reais a 3x, ou 1 minuto
real a 5x, se esse fator for alcançado em modo livre. IRQ100k conserva
100.000 eventos por segundo virtual, exigindo 300.000 por segundo real a 3x.

100 ms virtuais, 10.000 IRQs de 100 kHz: 3x exige no máximo 33,33 ms reais.
0,3x representa aproximadamente 333,33 ms. Precisamos eliminar cerca de 90%
do tempo atual, preservando trabalho e resultados. O orçamento é de cerca
de 3,33 microsegundos reais por IRQ, incluindo CPU, periféricos e Core.
Não alterar a frequência física nominal para produzir esse fator.

## Evidência que orienta a mudança

O perfil histórico registrou 240.008 run e 480.017 pump na vida do owner,
incluindo aquecimento/inicialização/parada. Isso mostra repetição excessiva,
mas as contagens precisam ser atualizadas dentro da janela medida.
Run/pump foi aproximadamente 64% em escopos inclusivos; isso não é uma
decomposição aditiva que permita prever ganho removendo uma função.

No microbenchmark, grant 1 custou aproximadamente 600–788 ns/instrução e
grant 16, 40–50 ns/instrução com cliente MSVC. Esse estímulo não contém o
circuito IRQ100k: demonstra amortização, não promete ganho de 10x no produto.
O registro histórico 1,714x usava cerca de 6,706 instruções/slice, mas não
explica seu próprio outlier nem pode ser comparado diretamente à carga atual.

## Arquitetura principal candidata

Trocar a coordenação por instrução por um executor até a próxima fronteira
observável. Um coordenador temporal reúne o menor prazo entre CPU/NVIC,
timers, periféricos, entradas, comandos, solver e observadores, inclusive
quiet. A CPU roda blocos internos entre essas fronteiras.

O backend deve parar antes de um MMIO não admitido, devolvendo ciclo, PC,
direção, largura e endereço. O Core avança o circuito até esse instante,
aplica a operação uma única vez e retoma. A resposta agregada também contém
clock/counters necessários, evitando chamadas redundantes por instrução.
O protótipo nativo de rendezvous já demonstra parte dessa capacidade.

RAM e registradores adiantados não podem ficar visíveis. Usar reserva privada
e checkpoint/prefixo para o caminho contínuo; medir journal/páginas sujas em
vez de presumir que copiar toda a RAM por lote será barato. Eventos novos
revogam a previsão. O circuito não pode avançar história irreversível antes
de a transação ser confirmável. Circuitos com certificado de estabilidade
podem ter um caminho direto; circuitos dinâmicos preservam integração e
observações nas bordas corretas. Não mascarar circuitos contínuos como discretos.

## Experimentos e critérios de decisão

1. Comparar teto 16 com orçamento temporal ainda conservador. Se os lotes
   reais continuarem unitários, abandonar a ideia de apenas aumentar o teto.
2. Testar quantum temporal 16 em executável privado. Qualquer recusa de
   MMIO/instante ou divergência elimina essa implementação, mesmo se rápida.
3. Prototipar o coordenador + rendezvous em uma fatia F411 IRQ100k. Medir
   chamadas por IRQ, instruções por run, retornos de orçamento zero, custo de
   checkpoints e fila. Grades iniciais: 8/16/32/64/128 instruções, sempre
   limitadas por eventos, nunca quantums cegos.
4. Se o lote ainda for caro, testar execução nativa na mesma thread dona,
   reduzindo rendezvous entre threads. Isso exige validar TLS, RCU, BQL,
   fechamento e reentrância; não remover proteções por suposição.
5. Comparar um calendário único de eventos com a coordenação atual para
   retirar o segundo pump e contabilizações repetidas. Preservar a ordem
   FIFO e a ordem dos núcleos em eventos simultâneos.

O primeiro protótipo deve superar 1x no fixture com estado equivalente antes
de ampliar periféricos. A meta final é 3x sustentado. Se não houver potencial
nas contagens/custos medidos, rever a arquitetura nesse ponto, antes de
expandir infraestrutura. Não declarar sucesso pelo microbenchmark.

## Validação e alternativas

Comparar RAM completa, registradores/flags/clock e todos os MMIOs, incluindo
leituras com efeitos, IRQs pendentes, eventos quiet, DMA, clocks fracionários,
Stop e entradas concorrentes. Depois medir sem instrumentação/compilação
concorrente, em pares alternados, com afinidade restaurada. Fazer janelas
curtas primeiro e ampliar duração somente após equivalência e estabilidade.
O coletor do PC permanece ligado. Preservar os candidatos recusados.

Reescrever TCG ou trocar o compilador não é a primeira aposta: a execução
amortizada já é muito mais barata no ensaio isolado, e trocar GCC/MSVC não
mostrou ganho suficiente. Processos adicionais aumentam a fronteira de
comunicação; GPU é uma aposta fraca para interrupções e controle irregular.
Uma especialização ARM pode ser reconsiderada se o executor por eventos,
já medido, mostrar que a tradução efetiva passou a dominar o custo.

## Medição efetiva do caminho IRQ e regra global

A medição controlada de [R10, IRQ100k](execucao/r10-global-speed-measurement/manifest.json)
executou 18 janelas de 500 ms virtuais, 50.000 IRQs cada, três repetições
para `1,00x`, `1,50x`, `2,00x`, `2,50x`, `3,00x` e Livre. Todas passaram,
com afinidade restaurada e encerramento concluído. A mediana geral foi
**0,272420x**; por fator, Livre **0,277225x**, 1,00x **0,268026x**,
1,50x **0,268880x**, 2,00x **0,271514x**, 2,50x **0,274946x** e
3,00x **0,275947x**. O fator pedido quase não muda a vazão desta carga:
o executor está limitado pelo custo de computar e despachar cada IRQ.
O custo mediano observado foi aproximadamente **36,72 µs de CPU por IRQ**
num único owner. Para cumprir 3x neste mesmo circuito de 100 kHz, o orçamento
é **3,33 µs/IRQ**; a redução necessária é da ordem de 11 vezes.

Esta evidência caracteriza o fixture checked F405 nesta máquina e não pode
ser generalizada como número para FPGA, CLP, áudio, gráficos, ESP32, AVR ou
SAM3X. Ela também não reduz o requisito global: toda plataforma deve receber
o mesmo instante/fator do relógio virtual comum, mantendo clocks configurados,
ordem, timestamps e amostras. Cada backend deve publicar fator solicitado,
fator efetivamente realizado e backlog/atraso; o produto não pode apresentar
`3,00x` como velocidade realizada quando só está acompanhando a 0,27x.
Modo Livre significa ausência de espera de parede, não garantia de uma taxa.

O verificador reproduz o manifesto a partir dos logs e valida hashes,
interrupções, fatores, afinidade e encerramento:
`py -3 docs/auditoria/execucao/r10-global-speed-measurement/verify.py`.
Uma tentativa auxiliar em 1 kHz foi recusada pelo próprio fixture ao verificar
o contador de aquecimento (`before==warmup/(1e9/hz)-1`); não entrou na amostra
e não é falha do produto. Próximo passo permanece o executor em lote até uma
fronteira observável, mas agora o alvo de redução está quantificado.

### Medição no circuito misto global

A [matriz global R09](execucao/r09-global-speed-live/manifest.json) agora
mede vazão efetiva no circuito **checked F411 + FPGA/GHDL + CLP** além de
conferir amostras. A campanha mede duas janelas ativas de 300 ms virtuais,
uma antes e outra depois da pausa deliberada de 20 ms no teste; essa pausa
fica fora do denominador. Três transições de 100 ms verificadas por janela
totalizam 600 ms virtuais por execução. Foram feitas três repetições por
fator em ordem rotacionada e três sequências dinâmicas.

| Solicitação | Mediana realizada (faixa das 3 repetições) |
|---|---:|
| Livre | 0,322609x (0,313716–0,333322) |
| 1,00x | 0,323665x (0,310654–0,335920) |
| 1,50x | 0,325774x (0,321854–0,340024) |
| 2,00x | 0,333955x (0,318361–0,344721) |
| 2,50x | 0,327270x (0,321109–0,337823) |
| 3,00x | 0,328907x (0,311451–0,330693) |
| troca dinâmica 1,00→1,50→2,00→2,50→3,00→Livre→1,50→1,00 | mediana 0,329102x (0,323268–0,335530) |

A mediana conjunta das 18 execuções fixas foi **0,326522x**; por fator, as
medianas ficaram de 0,322609x a 0,333955x. A vazão quase constante
reforça que o limite desta carga combinada é computacional e não o teto de
pacing. Os resultados são específicos deste fixture e desta máquina; não
estimam outros computadores ou placas. O recibo marca `scopeWebviewRenderingMeasured=true` e
`fullVsCodeRenderingMeasured=false`: o Scope real foi exercitado no Chromium,
mas ainda falta uma captura de ponta a ponta dentro do VS Code. O `verify.py` de R09 valida as 21 medições de vazão,
os hashes e os oráculos de conteúdo.

### Renderização Scope Webview sob a matriz global

O [recibo de renderização](execucao/r09-global-speed-live/scope-render-speed.json)
usa o `main.js` Scope do produto, `ScopeSeriesBuffer` e `XYChart` em Chromium.
Em cada repetição, envia 100.000 amostras virtuais de 100 kHz em 20
lotes de 5.000 pelo mesmo protocolo `delta`; o navegador processa 20 recibos,
retém as 100.000 amostras e pinta o SVG real. Três repetições por fator,
em ordem rotacionada, deram:

| Solicitação | Mediana do fluxo de 1 s virtual |
|---|---:|
| 1,00x | 0,974x |
| 1,50x | 1,458x |
| 2,00x | 1,899x |
| 2,50x | 2,354x |
| 3,00x | 2,866x |
| Livre | 45,872x |

Todas as 18 execuções confirmaram `lastAck=100000`, 20 ACKs,
traçado SVG com pelo menos 500 comandos e latência de pintura máxima
observada de 18,4 ms. O dado comprova a retenção/renderização da série
no webview de Scope e mostra o custo do navegador perto de 3x. O gerador de
lotes roda dentro do harness Chromium: isso isola a renderização, não mede
a travessia Core/IPC/VS Code ao vivo. Continua faltando essa composição
integral e teste de tela com os demais instrumentos.

### Ensaio do caminho de desenho compartilhado

O [recibo da tentativa](execucao/r09-global-speed-live/scope-chart-path-trial.json)
compara uma montagem direta da string SVG em `XYChart.path` com a versão
anterior de `map/join`, pelo mesmo Chromium/harness e 18 janelas de 100.000
amostras. A variante ficou 1,14% abaixo em 1,50x, 0,46% abaixo em 2,50x,
0,32% abaixo em 2,00x e 0,26% acima em 3,00x; Livre variou por ser sem pacing.
Não houve ganho consistente, então o código foi revertido. `XYChart.path`
é comum ao Scope e aos gráficos do Laboratório; este ensaio indica que a
montagem de comandos SVG não é hoje o gargalo dominante dessa carga. A
otimização de UI não deve ser promovida para todas as vistas sem perfil que
mostre ganho repetível.

### Próxima mudança estrutural após o protótipo de previsão

O recibo agregado evita parte das consultas separadas, mas o caminho ainda
depende de stepping e de repetidas entradas no Core. Não expandir o decoder
parcial como se isso substituísse o coordenador nativo. A alternativa a
ensaiar é um run até MMIO/prazo real, com prefixo privado e resolução quando
o Core alcança a fronteira, ou antes dela se surgir uma entrada/observação.

Antes de integrar lookahead de produção, medir a restauração barata: captura
numérica direta do estado reversível, sem serializar/decodificar snapshot
público a cada lote, e journal ou páginas sujas de RAM em vez de cópia
integral por grant. Preservar o formato público de save/load e o fallback
conservador. Instrumentar a restauração em unidades nativas donas; não
duplicar layouts QEMU no Core. O checkpoint atual, com dezenas de µs, não
cabe no orçamento de 3,33 µs por IRQ.

O coordenador deve impedir observação do prefixo privado e resolver CPU/RAM
antes de aplicar IRQ, DMA, debug ou observador no instante correspondente.
Não basta adiantar tempo do Core: callbacks do solver e periféricos não podem
consumir estado futuro. Uma chegada antecipada exige abortar/truncar e
reexecutar o prefixo necessário antes de admitir a entrada, sem repetir
efeitos MMIO. A recusa ocorre antes do acesso; instruções com efeitos parciais
exigem rollback ou fallback comprovado. Reserva/aceitação temporal e custos
de restauração fazem parte do protótipo, não gates a omitir para mostrar 3x.

Pacing, áudio e gráficos continuam usando timestamps virtuais. Lotes podem
transportar amostras em bloco, preservando cada amostra exigida; o fator de
velocidade não autoriza deslocar ou descartar dados. O avanço inicial é
delimitado ao fixture e não certifica automaticamente todos os sistemas.

## Resultado dos primeiros experimentos

Na comparação pareada de sete rodadas por backend (28 janelas medidas),
o teto 16 conservador atingiu mediana de 0,298919x em exclusivo e 0,302803x
em serviço. A mediana da razão candidato/referência foi 1,012443 em exclusivo
e 0,991514 em serviço: aproximadamente +1,24% e -0,85%. O teto isolado não
entregou o ganho necessário; essas variações não demonstram ganho estável.
Cada janela medida contém 100 ms virtuais e 10.000 interrupções, após
100 ms de aquecimento, sem profiling ou compilação concorrente.

Em execuções funcionais separadas, a RAM completa nos pontos de aquecimento
e encerramento e todas as linhas de MMIO do teto 16 foram iguais às da
referência, em ambos os backends. Esse oráculo não inclui snapshot de todos
os registradores e flags; a exigência completa permanece para o novo executor.
Os fatores das execuções com trace não servem como evidência de throughput.

Avançar também o quantum temporal para 16 falhou em ambos os backends antes
da janela medida. O diagnóstico encontrou CPU parada com status -105 após
quatro ciclos e a mensagem `checked MCU requires settled 32-bit module writes`.
Essa mensagem cobre validação de instante/largura; não identificar o endereço
ou um atraso exato só a partir dela. O marcador de inicialização permaneceu
zero. A variante foi rejeitada, sem remover as verificações para fazê-la passar.

Uma tentativa diagnóstica anterior foi recusada no startup por clock sem a
configuração racional correta (-129). Não é a mesma falha do quantum e não
entra na comparação. A execução diagnóstica válida usou explicitamente
`LASECSIMUL_LQEMU_CLOCK=rational`, horizonte idle e skip-empty-pump ligados.
As falhas de preparação e os candidatos continuam preservados no workspace.

Decisão: não promover nenhum dos dois ajustes à produção. O próximo passo
é o coordenador por fronteiras com recusa de MMIO antes do efeito e estado
privado, usando a infraestrutura já existente; não continuar procurando um
quantum fixo que apenas faça este teste passar. Ainda não há resultado 3x.

## Evidência e reprodução

[Manifesto](execucao/r10-irq-quantum-v2/manifesto.json) e
[pacote textual](execucao/r10-irq-quantum-v2/evidencias.zip): 72 entradas,
ZIP SHA-256 `d1e035b08ae7fb445d47c36409a6a483cfa2a4ab10d2bf4bc1dd69a6c8a15e3c`.
Incluem logs das 28 janelas, snapshots de RAM, traces, diagnósticos,
receitas/comandos e fontes próprios efetivamente gerados. O publicador
recalcula as medianas, confere hashes dos logs/artefatos gerados, equivalência
da RAM/MMIO e o fonte modificado de cada candidato. Não publica binários,
corpos de SDK ou telemetria do computador.

Todos os candidatos usam o mesmo grafo do Main, que inclui as mudanças
pendentes de compartilhamento de memória gerenciada; seus dois headers
foram arquivados por isso. Esta é comparação entre variantes desse grafo,
não medição direta do HEAD publicado. O novo builder acrescentou diagnóstico
depois das medições; os hashes originais de seus inputs permanecem nos
recibos. A verificação usa os artefatos gerados e os fontes exatos arquivados,
sem alegar que aquele script original ainda é idêntico ao arquivo atual.

Construção privada, sem alterar `core/src`:

```powershell
python -B engine/integration/qemu-static/build_current_irq_benchmark.py --core <main-report.json> --output <baseline-novo>
python -B engine/integration/qemu-static/build_irq_quantum_experiment.py --core <main-report.json> --output <cap16-novo>
python -B engine/integration/qemu-static/build_irq_quantum_experiment.py --coarse --diagnose --core <main-report.json> --output <coarse-novo>
python -B engine/integration/qemu-static/publish_irq_quantum_experiment.py --experiment <campanha-original> --output <publicacao-nova>
```

O publicador verifica a disposição da campanha original (`pilot-v2`,
`baseline`, `cap16-v2`, `coarse16`, `coarse16-diagnostic-v2`), não executa
novas medições. Os comandos das builds e diagnósticos estão nos recibos.
A comparação medida usou sete pares alternados por backend, afinidade CPU4,
clock racional, idle-horizon=1 e skip-empty-pump=1, fator solicitado livre
(zero no cliente), sem profiling ou compilações concorrentes. Não houve
rebuild nativo nesta etapa. O coletor do PC permaneceu ativo.

## Checkpoint nativo: remover custos antes de ampliar grants

A [captura direta e restauração seletiva](CAPTURA_DIRETA_CHECKPOINT_R10.md)
elimina a serialização intermediária do checkpoint e preserva traduções de
firmware imutável no rollback. Em 168 janelas pareadas de loop isolado, o
replay de 16 unidades caiu para 24,94 µs por bloco, razão mediana 4,965;
pela API do Core, o bloco ficou em 11,54 µs, razão 1,730. Esses números são
custos locais, não fatores de velocidade IRQ100k. A RAM ainda é copiada
integralmente e o orçamento de 3,33 µs por IRQ a 3x continua excedido.

Fontes integrados no produto, Main reconstruído e perfil fechado v10 com
47 payloads. A reconstrução nativa completa compilou 722 unidades, sem
reutilização de objetos, e passou 285 processos funcionais adicionais.
O próximo experimento é journal de escrita por backing/página, com captura
anterior ao efeito, aliases/helpers cobertos e rearme correto do TCG.
Depois, coordenador nativo até fronteira real de I/O e medição causal da
carga IRQ100k. Nenhum grant ampliado foi habilitado.

O [journal de primeira escrita](JOURNAL_PRIMEIRA_ESCRITA_R10.md) já foi
testado privadamente: copia 1–3 KiB no fixture de 128 KiB e restaura aliases
e helpers, incluindo um trecho final parcial. O rearme inicial de todo o TLB
regrediu; percorrer somente modos com traduções corrigiu essa regressão.
Passaram 330 e 348 processos funcionais, quatro controles negativos em
cada campanha e 336 janelas pareadas. Na versão final, o custo pelo Core
ficou em cerca de 10,49 µs/bloco, ganho pareado mediano de 8,6% no quantum
16, ainda insuficiente para 3x. Preservar o journal para o coordenador por
fronteiras; não criar atualização de distribuição ou habilitar lotes globais
com base apenas nesse ganho local. Não houve nova medição IRQ100k.


## Sondagem TCG medida na carga IRQ e rejeitada

A [sondagem com restaura??o e replay](SONDAGEM_TCG_IRQ_R10.md) substituiu o
previsor Thumb por execu??o real privada no TCG. Em 56 janelas medidas,
o exclusivo caiu para 0,153840x com v10 e 0,165637x com journal, contra
refer?ncias pr?ximas de 0,297x; raz?es pareadas 0,515 e 0,559. Os dois
controles de previs?o que cruzava I/O foram detectados. RAM/MMIO e os
snapshots de 17 registradores/contador/clock coincidiram com stepping;
as tentativas diagn?sticas tamb?m restauraram o estado ap?s cada probe.
Nenhum candidato foi promovido e o servi?o manteve o caminho sem sondagem.

N?o continuar com execu??o duplicada como caminho normal. A pr?xima
implementa??o deve reter e resolver uma ?nica execu??o: reserva espec?fica
de CPU/RAM, janela que inclua observadores, handoff expl?cito do fence,
aceite no rendezvous settled e recupera??o antes de entradas antecipadas.
Um frame nativo compacto, pool reutiliz?vel e receipt agregado precisam
caber no or?amento; o checkpoint atual de cerca de 10 ?s n?o basta.
O contrato e os gates est?o detalhados no documento da sondagem. N?o
habilitar isso com produtores desconhecidos, n?o expor RAM futura e n?o
omitir hooks/amostras. O objetivo de IRQ100k a 3x permanece aberto.


## Frame nativo compacto validado privadamente

O [frame nativo compacto](FRAME_NATIVO_COMPACTO_R10.md) substituiu o plano
port?til no checkpoint privado por uma imagem do mesmo dono, c?pia pr?pria
das tabelas MPU e pool TLS de 13.376 bytes. A imagem tamb?m ? reutilizada
na certifica??o de prefixo. Passaram 384 processos funcionais, incluindo
FPU/FPSCR, m?scaras/PSP, HardFault e lockup, e sete controles negativos.
As se??es p?blicas e o produtor num?rico anterior serviram de or?culos;
32 estados CPU/MPU em c?pias privadas verificaram dados apontados/can?rios.
Em 168 janelas, begin/run/commit de 16 unidades ficou em 5,03 ?s/bloco,
raz?o pareada 2,132; a transa??o no Core j? aceito ficou em 7,35 ?s,
raz?o 1,964. N?o ? resultado IRQ100k; ainda excede o or?amento de 3,33 ?s.
Duas unidades recompiladas sobre o journal; 205 exports/imports/recursos
preservados, sem promo??o ou rebuild completo. Pr?ximo: entrada agregada
e resolu??o de uma ?nica execu??o retida com reserva/observa??o causal.


## Opera??o agregada pronta para o coordenador

O [recibo de checkpoint agregado](RECIBO_CHECKPOINT_AGREGADO_R10.md) re?ne
begin/run/amostragem em uma chamada ao runtime. Depois de begin, falhas
retornam recibo com token vivo e status expl?cito, permitindo abort. Passaram
30 processos funcionais em tr?s frequ?ncias, recupera??o de duas falhas
injetadas e corrup??o de R7 detectada. Em 42 janelas, a raz?o pareada sobre
chamadas separadas com o mesmo recibo foi 1,486 em commit, 1,520 em prefixo
e 1,215 em abort. N?o ? medi??o IRQ nem de integra??o Scheduler. Preservados
205 exports/ordinais e uma entrada privada nova; sem promo??o ou rebuild
completo. Pr?ximo: handoff causal e reten??o de uma ?nica execu??o.


## Prioridade autorizada: remover passagens por instru??o

O usu?rio autorizou remo??o de excesso e retrabalho arquitetural, com
velocidade priorit?ria. A [contabiliza??o m?nima medida](IRQ_CONTABILIZACAO_MINIMA_R10.md)
eliminou uma consulta nativa por run e dispensou coleta de idle/registradores
no recibo usado pelo contador. Em 28 janelas IRQ100k, o exclusivo ficou em
0,295923x, raz?o pareada 1,004672; n?o h? ganho material demonstrado. Estado
RAM/registradores/clock/MMIO coincidiu em oito janelas funcionais e contador
corrompido foi detectado. N?o promover isoladamente nem continuar a sequ?ncia
de microajustes de consultas: concentrar a implementa??o na redu??o das
passagens completas de agendamento e na execu??o retida causal.


## Resultado futuro retido sem replay

O [resultado nativo retido](RESULTADO_NATIVO_RETIDO_R10.md) passou 45 processos
funcionais e dois controles negativos em três frequências. SEAL devolve a origem
aceita; APPLY instala CPU/RAM/clock guardados sem novo trabalho de instruções.
RAM e snapshot público inteiro coincidem, incluindo FPU e pré-MMIO; alterações
de RAM/código/IRQ/reset/clock recusam a aplicação. O snapshot completo encontrou
e permitiu corrigir o syndrome temporário de MMIO ainda não retirado, somente
no prefixo certificado. A publicação verifica bytes binários sem conversão Windows.
Três unidades nativas por variante, 719 reutilizadas, 205 exports preservados e
uma entrada privada nova; um cliente compilado e quatro reutilizados.
Ainda há cópia integral dos backings, alocações e flush global; sem medição IRQ,
integração Scheduler ou promoção. Próximo: handoff causal no Core, recuperação
antes de entradas antecipadas e deltas/pool. Meta integral e IRQ100k 3x abertos.


## Retenção combinada: resultado integrado e mudança de direção

A [retenção combinada na IRQ](IRQ_RETENCAO_COMBINADA_R10.md) foi medida no Core:
84 janelas pareadas somadas entre três candidatos, com RAM/17 registradores/
clock/MMIO iguais. Flush global: 0,008603x; invalidação seletiva: 0,009767x;
mais pool: 0,050450x, razão pareada 0,171524 contra stepping no mesmo grafo/
provedor. Serviço controle permaneceu aproximadamente 0,30x. Nenhum candidato
promovido; o caminho de produção continua preservado e 3x não foi atingido.
Duas campanhas nativas passaram 51 processos funcionais e três controles
negativos cada; SMC por alias detecta omissão da invalidação. Pool libera em
RELEASE. Perfil separado, sem uso como throughput, mostrou 88,5% das fases
instrumentadas em captura/cópia/conferência integral; abort médio 15,14 µs.
A próxima arquitetura deve combinar CPU/RAM privadas vivas, publicação de deltas,
reserva causal por participante e operação agregada. Rollback fica para
cancelamentos, não para cada bloco normal. A hipótese de flush global dominante
foi enfraquecida pelo A/B; não seguir atribuindo a ele toda a regressão.
Recuperação antecipada, DMA/observadores dinâmicos, velocidades globais, sete
plataformas/fidelidade, lifecycle/soak/RSS e distribuição permanecem abertos.
Meta integral ativa.


## Executor vivo: composição medida com duas áreas de memória

O [executor privado vivo](EXECUTOR_PRIVADO_VIVO_R10.md) combina frame compacto,
journal, backings privados, publicação esparsa, chamada agregada, fronteiras e
rastreamento persistente. CPU/RAM futuras permanecem vivas; commit não aborta,
restaura CPU ou repete instruções. IRQ100k final: 0,332550x, razão pareada 1,142436
contra stepping; serviço controle 0,299647x, razão 0,980256. Mais 28 janelas
diretas com/sem contador agregado não provaram vantagem adicional dessa peça.
getenv por contabilização causou perda numa combinação intermediária; foi
substituído por opção armazenada na vinculação. Variantes foram preservadas.

Passaram 48 processos funcionais com snapshots públicos inteiros, três controles
nativos, 100 inicializações finais, quatro processos IRQ diagnósticos e controle
de contador corrompido no Core. A recusa intermitente pré-MMIO foi localizada em
Object.ref do NVIC; só esses quatro bytes são normalizados numa cópia. Autoteste
altera todos os 4.864 bytes e exige recusa para todo o restante. Duas campanhas
finais somam 56 janelas medidas. Quatro unidades nativas por variante, 718 objetos
reutilizados, 205 exports preservados e uma entrada privada. 604 entradas textuais
arquivadas; sem promoção, telemetria ou cópia integral do corpo externo cputlb.c.

Próximo: reserva causal por participante e versões dos backings reais, ingresso/
DMA/observação antecipados, recuperação antes da mutação e combinação com o dono
dos periféricos. Circuito estático não certifica produtores desconhecidos.
1x/3x, fatores globais, sete plataformas/fidelidade, lifecycle/soak/RSS e
SDK/fontes/notices/CI/distribuição continuam abertos. Meta integral ativa.


## Recuperação anterior ao ingresso validada no Scheduler

A [recuperação de prefixo](RECUPERACAO_INGRESSO_R10.md) materializa o trabalho
anterior antes de admitir IRQ, escrita por alias estilo DMA ou observação.
A entrada é inserida depois da execução privada; o limite exclui todo o ns
empatado do Core. Write sincroniza os dois backings/aliases e invalida código;
mutações avançam revisão uma vez. API viva v1 preservada; export privado 207 novo.

Passaram 72 processos diferenciais no Scheduler real (3 frequências, 3 entradas,
4 posições, baseline/candidato), dois controles negativos e 48 processos de
regressão v1, com RAM/17 registradores/clock/snapshot inteiro em quatro fronteiras.
Foram preservadas e corrigidas duas tentativas: consulta de tamanho do snapshot
e entrada de instância IRQ sob BQL já adquirido. Quatro unidades nativas por
variante, 718 reutilizadas; um cliente novo e cinco reutilizados. Pacote de 473
entradas textuais. Sem benchmark ou promoção; 0,333x anterior não é nova medição.

Próximo: vincular reserva/versões ao runtime e memória gerenciada reais, ingressos
DMA/comandos/debug/observadores e recuperação automática antes da mutação.
O fixture fechado não certifica lease assíncrona ou controlador DMA completo.
IRQ100k 3x, velocidades globais, sete plataformas/fidelidade, lifecycle/soak/RSS
e fontes/SDK/notices/CI/distribuição permanecem abertos. Meta integral ativa.


## Handoff pré-evento no Scheduler do produto

O [hook pré-evento](HANDOFF_PRE_EVENTO_R10.md) executa recuperação fora do mutex
do Core antes da ação, incluindo quiet e evento de componente sem callback.
A identidade do Timer preserva a própria conclusão settled. Hook instalado exige
cobertura OtherInput e revoga a declaração antiga; não concede lease ao solver.

Main reconstruído; passaram quatro cenários GCC com controle negativo, sete
CTests MSVC e 72 processos diferenciais TCG com recuperação automática. Os
produtores não chamam recover. Controle nativo com apenas a chamada Scheduler
omitida recusa o input antes de agir; continuam os dois controles de replay/sync.
Recuperação conserva trabalho bruto. Clientes cost/ingress recompilados, quatro
reutilizados; provedor anterior íntegro, sem recompilação. Pacote com 289 entradas.
Sem benchmark: 0,333x anterior não foi medido novamente.

Registro/composição no runtime, backings gerenciados e produtores/observadores
reais continuam pendentes. Exceção impede a ação, mas não repete o evento retirado
nem limpa token nativo automaticamente. Solver, comandos fora da fila, debug,
reset/coortes e lease assíncrona exigem integração própria. IRQ100k 3x, fatores
globais, sete plataformas/fidelidade, lifecycle/soak/RSS e distribuição permanecem
abertos. Meta integral ativa.


### Escala temporal global

A base global ja existe no Scheduler central: `setRealTimeRate()` limita o avanco do relogio virtual da simulacao inteira, enquanto a extensao expoe 1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre. A barra de status separa fator solicitado e taxas medidas do circuito e do MCU. A selecao tambem desativa `targetStepUs`, para o piso de duracao dos ciclos nao competir com a velocidade pedida. O contrato permanece no tempo virtual comum do Core; nao se deve criar pacing isolado por LQEMU, FPGA ou CLP.

O requisito abrange LQEMU/STM32, ESP32, FPGA, CLP e futuros alvos: frequencias configuradas e ordem/instantes virtuais de IRQ, DMA, audio, graficos e demais observaveis permanecem iguais. Livre solicita avanco sem teto de pacing; o fator realmente atingido depende do host e deve ser medido. O modo legado de temporizacao ESP32 com dilatacao de instrucoes nao satisfaz o contrato; o modo exato e o padrao.

O que ainda precisa ser provado e a adesao de cada backend e caminho de execucao ao mesmo relogio, inclusive workers nativos, lockstep, pausa/retomada e entrada concorrente. Validar equivalencia temporal por plataforma e peripheral, e medir fator atingido com carga representativa. A existencia do controle na UI e do limite no Scheduler nao prova 3x, nem cobertura completa de hardware.

### Primitiva compartilhada de commit em fronteira futura (01/01/2027)

O Scheduler agora expoe `deferSpeculationCommitAt()`: um estado privado pode
permanecer sob reserva durante uma chamada de `runUntil`, enquanto o caminho
normal do Core avanca ate a fronteira aceita. O commit so ocorre depois do passo
do solver exatamente nesse instante e somente se a janela de todos os produtores
continuar valida. A fronteira precisa caber no alvo atual de `runUntil`; se flow
control, interrupcao ou outro limite impedir a chegada, o rollback ocorre antes
da chamada retornar, sem carregar estado privado para outro ciclo da worker.
Entrada nova, evento enfileirado, pausa, falha de convergencia ou recusa do
commit provoca rollback antes de processar mais trabalho. Eventos que ja estavam
agendados limitam o horizonte; a API nao pula eventos nem solver.

No MSVC, a regressao do Scheduler passou em sete alvos. O teste do commit futuro
confere os passos do solver de 3 em 3 ns, publica em 10 ns e deixa a simulacao
seguir ate 20 ns tanto no avancao sincrono quanto no caminho da worker. Tambem
cobre evento que invalida a reserva, commit recusado e `stop()` durante uma
reserva ativa. Isso estabelece apenas a primitiva global: nenhum executor de
MCU/FPGA/CLP a usa ainda,
nao houve benchmark IRQ100k, e nao existe ganho de vazao atribuido a esta mudanca.
O proximo passo e ligar o executor por fronteiras ao mesmo lease de entrada,
replay/rollback nativo e recibo agregado, e medir o custo do checkpoint versus
as chamadas e agendamentos removidos.

Gate de integracao confirmado no Core atual: `AcceptedAccessView::available()`
fica falso enquanto o probe reserva o estado. O callback normal de
`McuComponent::acceptInputs()` recusa essa condicao antes de acessar os
perifericos. Portanto, nao se deve plugar o defer diretamente no pump atual:
o executor precisa estacionar/cancelar antes de callbacks que exigem o estado
aceito, ou usar um staging privado de entradas com revogacao e replay. A
primitiva limita-se ao `runUntil` que a iniciou e faz rollback se esse alvo nao
for alcancado; ela ainda nao resolve essa fronteira de propriedade.

Analise de fronteira no checkout em 01/01/2027: `CheckedPeripheralAccess::checkedPeripheralDeadline()` cobre deadlines internos de RCC, timers, USART e DMA; seu proprio contrato exclui estabilidade eletrica/solver. Ja existe `McuComponent::noteAnalogStep()`, que calcula `m_analogHoldsUntilNs` e publica esse horizonte para o caminho QEMU VNext-B. O executor checked nao consome esse horizonte. As mutacoes checked de perifericos passam pelo `AcceptedAccess` e revogam o produtor antes da escrita, mas `acceptInputs()` roda durante o settle normal e nao pode simplesmente ignorar uma mudanca enquanto a CPU privada estiver reservada.

Isso identifica uma dependencia estrutural: `CheckedCpuScheduler::step()` executa a chamada nativa de forma sincrona dentro do callback do worker do Core. Esse worker nao pode continuar o solver em paralelo enquanto a CPU calcula um prefixo futuro. Um lote limitado por horizonte analogico, sozinho, ainda faria callback de MMIO futuro antes de o Core aceitar aquele instante. A arquitetura precisa separar a execucao nativa do worker do Core, ou introduzir um executor cooperativo que devolva controle em cada fronteira observavel; entradas e MMIO futuros ficam em staging e so se tornam efeitos aceitos na ordem do Scheduler. A janela de estabilidade deve abranger tambem sinais eletricos, mutacoes/commands, memoria/DMA, clock, IRQ, observadores e Stop. O limite heuristico atual de tensao nao substitui essa prova de dominio.

Revalidacao do checkout em 01/01/2027: o build MSVC Release de
`scheduler_accepted_commit_test` recompilou o Scheduler atual e suas
dependencias. O CTest `scheduler_accepted_commit` passou (1/1). Isso atualiza a
evidencia da primitiva, sem alterar o limite acima: ainda nao ha consumidor de
producao nem throughput IRQ medido.

## Ordem real dos callbacks no limite adiado (revalidada no checkout atual)

`Scheduler::runUntil()` confirma a convergencia/aceitacao do passo e executa,
nesta ordem, `reconcileAcceptedInputsLocked()`, `m_stableStep` e somente depois
o commit adiado quando `m_nowNs` chega ao limite. `reconcileAcceptedInputsLocked()`
pode chamar `SimulationSession` e `McuComponent::acceptInputs()`, que exige
`AcceptedAccessView::available()`. Durante a reserva esse acesso esta fechado;
por isso o callback normal falha antes do commit privado. `m_stableStep` tambem
e um observador de estado aceito, nao um hook que o executor possa ignorar sem
provar que nao publica amostras/series.

O proximo contrato nao pode apenas inverter duas chamadas: publicar CPU/MMIO
antes do solver no limite pode exigir novo settle, enquanto aceitar entradas
antes da CPU pode fazer o firmware ler o estado anterior. E preciso dividir os
consumidores em fases explicitas: preparar entradas sem efeitos, manter valores
em staging enquanto o lease vale, publicar o resultado CPU/periferico no limite,
resolver o settle de feedback causado por essas saidas e entao liberar
observadores em ordem. Qualquer revogacao cancela o prefixo privado e reaplica
a entrada no timestamp aceito. Esse protocolo deve ser propriedade do Core e
oferecer adaptadores para MCU, FPGA, CLP e consumidores de audio/graficos; a
implementacao atual nao oferece essas fases e continua sem consumidor de
producao para `deferSpeculationCommitAt()`.

## Regra de generalizacao para toda a simulacao

O fator de velocidade e global e pertence ao Scheduler. A taxa virtual pedida
nao altera clocks internos, frequencias configuradas, quantidade de IRQs,
amostras, timestamps nem a ordem observavel dos eventos. `Livre` remove a
espera pelo relogio de parede; nao autoriza saltar trabalho, descartar eventos
ou esconder backlog. Essa regra vale para MCU/ESP32, FPGA, CLP, DMA, audio,
graficos, instrumentos e futuras plataformas.

O atual gargalo de IRQ100k foi medido num executor LQEMU ARM e nao deve ser
apresentado como gargalo equivalente de todas as plataformas. A primitiva de
reserva/rollback no Scheduler e compartilhavel, mas continua sem consumidor no
executor de produto. Para conectar qualquer backend, a fronteira precisa
receber entradas em staging durante a reserva, invalidar a janela ao surgir
entrada concorrente e aplicar/reexecutar essa entrada no instante aceito. Um
backend nao pode contornar `AcceptedAccessView` nem expor RAM/estado privado a
callbacks de outro componente.

Cada otimizacao deve identificar separadamente: (1) trabalho amortizado dentro
do backend, (2) trabalho comum removido do Scheduler/Core, (3) estado aceito
preservado, (4) taxa realizada por subsistema e (5) custo de backpressure e
renderizacao. O aceite transversal compara timestamps, ordem, contagem e
conteudo sob fatores fixos, `Livre`, troca dinamica, pausa e entrada durante
execucao. Reutilizar um ganho do caminho comum e obrigatorio quando a mesma
fronteira existe em outros participantes; nao extrapolar resultado medido num
backend para outro sem medir sua taxa.

Estado: contrato global de velocidade e cobertura funcional multiplataforma
estao registrados em R09; a reserva especulativa comum foi implementada e
testada isoladamente no Scheduler em R10. A ligacao segura ao executor e o
ganho sustentado continuam pendentes. Esta infraestrutura nao representa ganho
de desempenho do produto e nao fecha a meta de 3x.

### Eliminacao de leitura duplicada no barramento de memoria

`CheckedMemoryBus::read()` ja traduzia e validava a faixa inteira em RAM
contigua, depois chamava `lq_memory_read()`, que repetia a busca de pagina e
permissoes antes de copiar os mesmos bytes. O caminho agora le little-endian
diretamente do host pointer validado. O guard continua antes da leitura; o
mapa e imutavel durante a vida do barramento e aliases continuam resolvidos
pela traducao. A escrita ja usava o ponteiro validado uma unica vez e conserva
o journal de aliases/invalidation.

Verificacao em MSVC: `checked_memory_bus_test` passou; `checked_st_dma_burst_ip_test`
passou com 1.113.666 verificacoes. Os executaveis integrados de STM32 DMA e
USART-DMA foram compilados, mas exigem argumentos de campanha e nao foram
contados como executados nesta etapa. O microbenchmark A/B em MSVC Release esta
preservado em [benchmark reproduzivel](benchmarks/checked-memory-read/README.md).
Dois processos com 31 pares alternados e 4.000.000 de leituras por variante
deram medianas pareadas de 1,61628x e 1,65611x; a faixa entre pares foi ampla,
1,04x–2,63x, por variacao do host. Isso apoia a hipotese de custo duplicado
somente no loop isolado do barramento compartilhado, atualmente usado pelo DMA
checked STM32. Nao mede a campanha DMA completa, IRQ100k ou outras plataformas.

### Batch de publicacao VNEXT_B medido na matriz global (01/01/2027)

O limiar experimental `LASECSIMUL_LOCKSTEP_BATCH_NS` foi comparado no runner
oficial MCU/PLC/FPGA, preservando hashes de fontes, firmware, QEMU, adaptador,
VPI, GHDL e executavel de teste. O controle usa 10 us (default atual); o
candidato usa 20 ms. Cada campanha executou 14 combinacoes: legacy e rational,
1,00x, 1,50x, 2,00x, 2,50x, 3,00x, Livre e troca dinamica. As 28 execucoes
passaram nos oito samples funcionais com os mesmos timestamps/valores do
oraculo. Evidencia completa, saidas e hashes: [A/B do batch
VNEXT_B](execucao/r11-global-speed-mixed/batching-ab.json).

Mesmo com todas as entradas de codigo e binarios iguais entre as variantes, o
fator medio foi 0,500642x no default e 0,500541x em 20 ms. Por configuracao,
20 ms oscilou entre -9,554% e +7,799%; a troca dinamica caiu 9,554% no legacy,
e 3,00x rational caiu 8,712%. O limiar maior nao fornece ganho estavel nem
resolve a falta de tempo real. Nao promover para default. O resultado elimina
batching de chamadas ao pump de artefato como solucao isolada e reforca a
proxima mudanca estrutural: desacoplar o avanco do solver do tempo de parede,
com reservas causais e efeitos staged no Core compartilhado. O teste e uma
carga MCU/PLC/FPGA, nao valida audio/graficos nem as outras plataformas.

### R59 — ganho de 58% na IRQ100k, com o gate de 3x ainda aberto

O Core atual foi medido no mesmo fixture F411/100 kHz de R49 em sete pares
alternados, com 50.000 IRQs por janela, 500 ms virtuais, mesma DLL R45,
descriptor, firmware, afinidade e variaveis `rational`, `idle_horizon=1` e
`skip_empty_pump=1`. Baseline: mediana `0,29568x`; atual: `0,46064x`; razao
pareada mediana `1,58395x`, bootstrap 95% `1,50271x..1,59459x`. Tres pares
extras preservaram byte a byte os 128 KiB de RAM nas fronteiras de
aquecimento e fim medido. Ver [artefato, resultados e verificador R59](execucao/r59-current-core-irq100k/README.md).

Com profiling isolado, 100.000 de 100.000 tentativas abriram janela, nenhuma
foi recusada e 550.000 ciclos virtuais foram executados em lote no intervalo
medido. Tres runs sem profiling por fator resultaram em medianas entre
`0,4509x` e `0,4693x`; o modo Livre nao elimina o limite computacional, e
`3,00x` continua sem aceite. O ganho e do conjunto Core R49->R59 e nao pode ser
atribuido somente a leases. O proximo corte precisa reduzir travessias e
despachos por IRQ restantes: o lote diagnostico tem media de cerca de 5,5
ciclos, e ainda falta aproximadamente `6,5x` para a meta de 3x a partir da
taxa atual. Equivalencia completa de MMIO/IRQ/DMA, concorrencia, mais
plataformas, soak/RSS e build/distribuicao continuam como gates separados.

### R60 — o lote para na fronteira loud do Scheduler

Uma compilacao diagnostica do Core contou os motivos de corte da reserva, sem
usar o resultado para comparar velocidade. Em 100.000 tentativas medidas, as
100.000 coincidiram com uma fronteira da fila de eventos e 49.990 tambem
coincidiram com `runUntil`; nao houve corte por evento quiet, passo maximo,
pacing, consumidor ou prazo de produtor. A media do lote foi 5,5 ciclos. O
perfil indica que a proxima etapa deve conectar preparacao privada,
cancelamento/replay e commit causal atraves da fronteira loud, preservando a
ordem aceita do Core; aumentar o quantum sozinho nao atravessa essa barreira.
O componente que agenda cada evento ainda precisa ser identificado. Ver
[R60 e seus logs](execucao/r60-window-cap-profile/README.md).

A decomposicao foi estendida ate o commit: houve 49.999 fronteiras Timer,
50.001 fronteiras callback (todas Soft), exatamente 50.000 commits staged de
MMIO e zero commits nas categorias leitura, escrita direta ou `afterAdvance`.
A igualdade de contagens sugeriu um handoff por escrita, mas nao provava que
eram os mesmos eventos; a atribuicao posterior R69 corrigiu essa inferencia.
O caminho seguinte deve identificar a origem das fronteiras sem alterar a
ordem aceita do Scheduler.

### R61 — tentativa de payload compacto retirada

A variante R61 guardou dados de escrita staged ate o commit em vez de uma
`std::function`, mas manteve um callback por escrita no Core. Em 21 pares
alternados sem profiling, a razao pareada mediana foi `0,97688x` (-2,31%), com
bootstrap 95% `0,96665x..1,01267x`; portanto nao houve ganho confirmado. A
mudanca foi revertida. Proximo: reduzir o trabalho real de cada evento de
publicacao ou encontrar agrupamento que prove FIFO/timestamp, sem promover um
payload menor como substituto de throughput. Evidencia e patch avaliado em
[R61](execucao/r61-staged-write-payload/README.md).

### R68 — sem timestamp compartilhado para coalescer writes

A medicao R68 contou 50.000 staged writes no trecho IRQ100k medido e zero
escritas compartilhando timestamp. No acumulado desde o aquecimento, 60.006
commits formaram 60.006 grupos. Coalescer callbacks por timestamp nao reduz
eventos nesta carga; a hipotese fica descartada para esta fixture. R67 ja
mostrara zero timers enfileirados a ate 1.000 ns dessas escritas, entao os dois
fluxos observados nao oferecem uma fusao local. O fator de 0,472x foi medido
com profiling e nao e throughput de producao. Evidencia: [R68 staged timestamp
groups](execucao/r68-staged-timestamp-groups/README.md).

O trabalho seguinte precisa remover custo de publicacao/dispatch sem depender
de timestamps coincidentes, ou mudar a arquitetura para executar um prefixo
causal maior e publicar seus efeitos na fronteira global aceita. Nenhuma
coalescencia foi implementada a partir desta medicao.

### R69 — callbacks de fronteira sem origem atribuida

O Scheduler agora conserva a origem de callbacks MCU no campo de componente
sem inserir esse índice em `dirtySet`; eventos tradicionais de componente
continuam marcando dirty. O teste `scheduler_input_domain` valida os dois
campos e passou em MSVC Release. Na IRQ100k, o profiling viu 60.008 fronteiras
callback no total, das quais zero carregavam índice de origem; no trecho
medido foram 50.001 callbacks de fronteira e 50.000 commits staged. O
`CheckedCpuScheduler` confirmou origem 0 para seus commits. Portanto, R60/R68
nao autorizam atribuir as fronteiras aos commits apenas pela igualdade de
contagens: os callbacks que limitam a janela continuam vindo de outro ponto
na fila ou precedem os commits no mesmo instante. Fator 0,471x com profiling
habilitado nao e medida de produto. Evidencia: [R69](execucao/r69-event-source-attribution/README.md).

A proxima investigacao deve rastrear quem agenda os callbacks nao atribuídos
e comparar timestamp/ordem com os commits staged antes de remover qualquer
fronteira.

### R70 — rota de enfileiramento das fronteiras

O profiling agora registra qual API originou o próximo callback da fila. Na IRQ100k F411, as 50.001 fronteiras callback medidas passaram por `scheduleAt` genérico; `scheduleAtInWindow`, `scheduleEvent`, `scheduleEventUnlocked` e callback atribuído a componente ficaram em zero. Isso localiza a rota, mas ainda não identifica o chamador concreto nem a causalidade temporal com staged writes. Não coalescer nem remover antes de rastrear caller, timestamp e sequência. Os sete testes do Scheduler passaram em MSVC Release; o último fator diagnóstico foi 0,463x com profiling, sem valor como throughput de produto. Evidência: [R70](execucao/r70-callback-origin/README.md).
