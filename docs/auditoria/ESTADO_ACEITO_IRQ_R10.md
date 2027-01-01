# Estado aceito agregado e consultas — R10

Continuidade: a [prova de domínio CPU/timer](DOMINIO_CPU_TIMER_R10.md) trouxe o
salto que o cache isolado não entregou: 1,423660x / razão 4,306719 sobre o Core,
no fixture fechado com modelos reais. A integração e as garantias globais ainda
estão pendentes; os resultados e limites abaixo pertencem à etapa do recibo.

O [perfil nativo](PERFIL_NATIVO_IRQ_R10.md) apontou 220 mil consultas entre
340 mil despachos em 200 ms virtuais. O experimento agora implementa um recibo
agregado privado no dono e seu consumo pelo cliente gerenciado. **A redução de
consultas não trouxe ganho suficiente de throughput. Não ativar no produto.**

## Resultado medido

Todas as janelas usam 100 ms virtuais medidos após 100 ms de aquecimento,
IRQ100k, mesma frequência configurada e sem instrumentação de tempos internos.
Cada campanha compara pares na mesma composição nativa, com serviço de controle.

| Composição | Janelas | Exclusivo, mediana | Razão pareada | Serviço, razão |
|---|---:|---:|---:|---:|
| Captura completa após cada operação | 28 | 0,330037x | 1,004647 | 0,988347 |
| Captura seletiva + cache de espera sob demanda | 28 | 0,330050x | 1,023830 | 1,045916 |
| Direta: Core novo com provedor anterior/novo | 12 | 0,336938x | 1,032944 | 0,985882 |

As duas primeiras linhas usam o cliente mínimo-quatro anterior como referência.
A terceira conserva o mesmo Core novo e troca a implementação nativa do recibo,
incluindo o indicador de disponibilidade do estado de espera. Não isola o efeito
do cast, de cada campo ou do cache. Três pares nessa ablação são evidência limitada.

O controle de serviço variou mais que o ganho exclusivo na campanha selecionada.
Os dados não sustentam uma aceleração grande nem uma vantagem robusta do cache.
0,330x deixa aproximadamente nove vezes de throughput até 3x. O resultado anterior
0,342118x pertence a outra campanha; não afirmar regressão contra ele comparando
medianas históricas de janelas diferentes.

As leituras atendidas pelo recibo somam cerca de 220 mil na vida de 200 ms virtuais.
Ainda há aproximadamente 80 mil entradas TCG e a coordenação por unidade/IRQ.
Contagem de chamadas removidas não equivale a fração de tempo eliminada.

## Implementação delimitada

- Export privado **208**, `lq_test_live_accepted_api`, sem substituir os 207
  anteriores. A extensão reúne execução, resolução, recuperação, escrita,
  IRQ e idle com metadados capturados no mesmo dono.
- Identidade da instância, sequência monotônica, revisão e tamanho/versão do
  pacote são conferidos. O recibo vivo anterior conserva geração, token e
  relógio. Futuro ativo não produz estado marcado como aceito.
- PC/contador são capturados diretamente no contexto Cortex-M4F previamente
  validado pela vinculação viva. A posição de `CPUState` em `ARMCPU` tem
  `static_assert`; topologia/modelo não podem mudar nessa vinculação. Não se
  generaliza esse acesso a outro modelo ou serviço.
- Espera/deadline seguem a semântica da consulta pública. A última variante
  evita recapturá-los após IRQ/escrita e admite preenchimento sob demanda.
  O cache continua passando pelas permissões de acesso do Core.
- Mutações, tentativas recusadas e futuras execuções invalidam o estado antes
  da chamada. `request_exit`, inclusive por requester em outra thread, avança
  uma epoch atômica. A captura só é reutilizada com epoch estável.
- Metadados opcionais inconsistentes são recusados; o cliente desativa essa
  otimização e segue pelas APIs anteriores. Isso pressupõe o provedor confiável
  do experimento e o recibo de operação intacto, não tolerância geral a um
  backend malicioso ou a corrupção de toda a resposta.

Dois arquivos nativos recompilados por variante, 720 objetos reutilizados.
Um cliente de sessão e dois componentes privados recompilados; driver e entrada
reutilizados. Main continua o da etapa de falha pré-evento. Nenhum fonte do Core
do produto foi alterado por esta etapa. Os dois headers pendentes de memória
gerenciada continuam preservados e identificados como inputs anteriores.

## Verificação funcional e controles

Passaram três processos com comparação de **cada observação em cache** contra as
consultas nativas originais. Snapshots públicos inteiros da CPU, RAM completa,
17 registradores, contador/clock e trace MMIO/timestamps são iguais à referência.
A recuperação tardia materializa zero ou uma unidade, respectivamente, antes de
uma observação, escrita aceita e IRQ inativa; os dois casos realmente conservam
um futuro no limiar quatro. A injeção anterior podia atingir um bloco de três
unidades descartado pelo seletor, portanto não demonstrava recuperação nessa
composição. A condição do fixture foi corrigida e a tentativa mantida.

Dois controles corrompem somente o PC agregado ou a revisão dos metadados.
Ambos são detectados, desativam o cache e terminam com estado e MMIO completos
iguais, além de liberar TCG/RCU. O controle de PC usa a verificação diagnóstica
contra consulta separada; não significa detecção automática de PC incorreto
com essa verificação desligada.

Um probe separado compara as sessões anterior/nova após mudar/restaurar PC,
reaplicar a mesma frequência, tentar uma mutação inválida e solicitar saída por
uma thread produtora. O terceiro controle omite apenas a epoch de saída:
a comparação detecta o estado de espera obsoleto, recusa o cache e preserva
o resultado. Os três processos com esse probe mantêm estado/MMIO iguais.

Passaram ainda **48 processos** do corpus vivo v1 nas frequências 12/16/168 MHz,
com ALU, FPU, MMIO, sleep, SMC, descarte, revisão e exit. Isso verifica a
compatibilidade desse corpus; não certifica todas as APIs ou as sete plataformas.

## Falhas preservadas e limites

A primeira reação a uma revisão incorreta era lançar exceção ao devolver o
ingresso. O processo do controle terminou com `0xC0000409`, sem teardown. A versão
final recusa os metadados opcionais e faz fallback; o mesmo controle agora
termina normalmente, com equivalência integral e TCG/RCU liberados.

O primeiro probe solicitava saída na observação de aquecimento e retomava o
firmware. **A sessão anterior também recusou o idle catch-up com `-EAGAIN`**,
encerrando limpidamente com erro. O teste final de invalidação ocorre na
observação terminal, sem retomar execução depois do pedido. Ele prova a leitura
de espera após saída e a detecção da epoch omitida; **não prova saída isolada
seguida de retomada**. Esse gate de runtime permanece aberto e a falha original
está no pacote. Não ocultar a limitação como sucesso de ciclo de vida geral.

O cache não concede reserva a produtores desconhecidos, solver, observadores
assíncronos, reset/coortes ou multicore. Serviço usa o caminho anterior e serve
de controle, sem reivindicar suporte a snapshot completo da CPU nesse perfil.

## Próxima decisão arquitetural

Não expandir esse cache para novos chips esperando obter 3x. A próxima prova
precisa eliminar a volta ao Scheduler por unidade, reunindo **CPU e periféricos
de um domínio temporal** até a próxima fronteira externa comprovada. O recibo
fica disponível como ferramenta dessa composição, sem obrigar seu uso.

O adapter real `CheckedStm32GpioAdapter.cpp` já tem estado candidato de clock,
timer/link, USART e DMA, mas também contém ponteiros para timers, barramento de
memória e flags de publicação. Não fazer um `memcpy` do domínio inteiro nem
concluir que os campos candidatos existentes implementam rollback completo.
Começar por uma fatia CPU + timer/RCC e mapear explicitamente cada efeito,
deadline, IRQ e publicação. Depois estender USART/DMA, aliases e observadores.

O próximo experimento deve comparar a implementação real dos modelos nas duas
composições, conservar os timestamps virtuais, parar antes de um consumidor fora
do domínio e recuperar antes de entrada antecipada. Deve medir redução das
entradas TCG e dos agendamentos, além de throughput. Oráculos completos e
controles negativos continuam obrigatórios; não substituir o modelo por uma
sequência fixa de IRQ ou modificar a frequência para fabricar velocidade.

Contrato global preservado: 1 segundo real = 3 segundos virtuais, frequências
configuradas inalteradas, modos 1/1,5/2/2,5/3/livre e dados de gráficos/áudio nos
instantes virtuais corretos. MCU/FPGA/CLP, sete plataformas/fidelidade, reserva
geral, lifecycle/soak/RSS e fontes/SDK/notices/CI/distribuição seguem pendentes.
A auditoria integral continua ativa.

## Evidência

[Manifesto](execucao/r10-estado-aceito-v1/manifesto.json) e
[pacote textual](execucao/r10-estado-aceito-v1/evidencias.zip) conservam fontes
próprios, comandos, relatórios, logs, snapshots e RAM em hexadecimal, inclusive
as tentativas recusadas. Não contêm DLL/OBJ, SDK integral ou telemetria do PC.
São 473 entradas; SHA-256 do ZIP:
`18dfb91ac656cb0c861d529c3bf796b1b83cb62dfeee914c2d230bf0818b8264`.
Campanha final `campaign-v2`, Native `native-v4`, cliente `client-v4`; controles
em `verification-v4` e `invalidation-v3`, regressão em `regression-v2`.

Ferramentas em `engine/integration/qemu-static/`, prefixos
`live_accepted_*`, `accepted_state_*`, `accepted_invalidation_*`,
`prepare_live_accepted_state.py`, `build_live_accepted_state.py`,
`build_accepted_invalidation.py`, `test_live_accepted_state.py`,
`test_accepted_invalidation.py` e `publish_live_accepted_state.py`.
