# Entrada nativa: experimento de armazenamento de chamadas

Em 24/12/2026, foi testada uma hipótese delimitada do custo de entrada ARM:
reduzir a inicialização do registro interno `Call`, usado pelo wrapper da
API checked e pelo serviço. O tamanho caiu de **240 para 88 bytes**, mas
o ganho observado de IRQ100k foi pequeno e inconsistente entre pares.
**A mudança não foi promovida ao código de produção.** A regressão de
desempenho, o tempo real em IRQ100k e a auditoria integral continuam abertos.

## Composição efetivamente usada

A referência nativa é a reconstrução integral de 916 unidades da campanha
de [recurso próprio](RECURSO_PROVEDOR_R02.md), SHA256
`b21eebccdb61efb5979e1cdd99c88d5b89c5a5c5608affff160bb4c875521ac1`.
O Core usa os 80 objetos comuns e a biblioteca de bridge aceitos no corpus
SAM/ADC. Um cliente benchmark novo foi ligado a esses objetos, sem recompilar
o Core. Foram compilados os quatro ELFs próprios do runner IRQ, incluindo
o controle com incremento duplicado do contador.

O smoke inicial verificou esse controle negativo, as frequências de 1/10/100 kHz
e um diagnóstico de eventos separado. Suas amostras únicas foram
22,07457x/2,71771x/0,28283x. Elas verificam a composição e o contador;
não formam uma mediana sustentada nem calculam o ganho do experimento.

O experimento recompilou somente `arm_engine.c` em diretório privado e
reutilizou os outros 915 objetos. O scan do compilador foi confrontado
com os fontes e requisitos externos declarados, mais o único fonte próprio
candidato. O link preserva as respostas de símbolos e substitui apenas
o objeto correspondente. Não houve reconstrução integral da candidata,
promoção de provider, alteração de marcadores ou modificação de firmware
entre os dois braços medidos.

## Hipótese e cuidado com aliases

O registro original armazena simultaneamente entradas e resultados de
operações mutuamente exclusivas. A candidata usa uma união para essas áreas.
`op` e `value` permanecem fora dela: o serviço lê `value` novamente **depois**
de escrever `run`, para reconhecer uma fronteira sem grant. Sobrepor também
o orçamento poderia perder essa informação. A união não altera os tipos,
tabelas ou tamanhos da ABI pública, somente o registro interno dessa unidade.

Uma sonda de tipos, compilada pelo mesmo compilador nativo, confirmou os
tamanhos 240/88. Na publicação, seus cinco headers próprios foram confrontados
com o índice Git e os correspondentes no pacote nativo congelado, normalizando
somente CRLF/LF. Esse confronto posterior da sonda é separado do scan real da
candidata, verificado antes da compilação. Não se afirma que a redução de
63,3% no registro corresponda a redução igual no tempo de execução.

Passaram 20 processos dos clientes nativos GCC/MSVC, com legacy/rational
e modos normal/frontier/throw/abi/idle-query. São testes selecionados de
contrato, não um aceite completo de todos os usos de armazenamento sobreposto,
snapshots, corpus HAL/Arduino, concorrência ou lifecycle.

## Comparação no circuito real

Foram 14 pares, alternando a ordem referência/candidata. Cada processo
executou 100 ms virtuais de aquecimento e mediu outros 100 ms, em Livre,
HSI nominal de 16 MHz e TIM2 a 100 kHz. O mesmo executável, ELF e descritor
foram usados nos dois braços. Idle por deadline e elisão de pump vazio
estavam explicitamente ligados. Não houve profiling ou compilação durante
os pares. Todos os processos confirmaram **10.000 IRQs** na janela medida,
IPSR esperado e restauração da afinidade do owner na CPU lógica 4.

| Bloco de sete pares | Mediana referência | Mediana compacta | Variação das medianas |
|---|---:|---:|---:|
| Primeiro | 0,284444x | 0,285537x | +0,3844% |
| Segundo | 0,282908x | 0,284361x | +0,5134% |

A candidata foi mais rápida em 7/14 pares. As razões individuais
compacta/referência ficaram entre 0,93151 e 1,12244. Todos os pares foram
mantidos. O plano de energia foi conferido antes/depois; frequência efetiva
e interferência externa do host não foram isoladas. Não há demonstração
de ganho consistente ou sustentado suficiente para justificar promover essa
complexidade de aliases. Isso não prova custo nulo de inicialização em
qualquer firmware/host, nem explica causalmente 1,11x/1,71x históricos.

## Evidência e repetição

O [manifesto](execucao/r10-call-storage/manifesto.json) vincula
[89 entradas textuais](execucao/r10-call-storage/evidencia-texto.zip):
relatórios, comandos, logs, fonte candidato próprio, sonda e scripts.
Não contém executáveis, DLLs, objetos, fontes SDK, imagens ou logs privados
de saúde do PC. Os dois primeiros preflights pararam na sonda de tipos por
include ausente de `lqemu/time.h`; comandos e erros foram preservados.
Corrigido o include do runner para `engine/core/include`, a execução usou
outro diretório. O coletor também corrigiu o mapeamento do header congelado,
que fica em `native/src-module/include`, comparando seus bytes em vez de
assumir que estaria em `project/engine/core/include`.

O runner [experiment_call_storage.py](../../engine/integration/qemu-static/experiment_call_storage.py)
recebe `--native <report-integral> --benchmark <pasta-benchmark-atual>
--clients <campanha-clientes/report.json> --output <pasta-nova>`.
O benchmark prévio é produzido por `benchmark_checked_irq.py --smoke`, com
`--core-manifest`, `--native-manifest`, `--empty-pump 1`, `--duration-ms 100`,
provider e descritor da composição. Caminhos, flags e hashes exatos estão
nos relatórios. O coletor é específico desta decisão de não promoção.

O próximo trabalho de desempenho deve atacar a execução/entrada efetiva
identificada no [perfil nativo](PUBLICACAO_RELOGIO_R10.md), com fronteiras
observáveis explícitas. Aumentar grants no circuito contínuo exigiria parar
antes de efeitos MMIO/RAM/IRQ/DMA e publicar estados somente no tempo aceito;
o ganho isolado de grants maiores não autoriza executar esses efeitos no
futuro. A resolução e a fidelidade devem ser preservadas, assim como todas
as amostras. R01/R02/R04/R06–R10 e os demais gates pendentes da auditoria
integral permanecem abertos.
