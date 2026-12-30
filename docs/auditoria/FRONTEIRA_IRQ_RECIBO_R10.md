# IRQ100k: previsão sem efeitos e recibo nativo agregado

## Resultado e decisão

O protótipo final atingiu mediana de **0,357394x** em exclusivo, com razão
pareada candidato/referência de **1,214867**: cerca de **21,5% de ganho**.
Não atingiu o gate de 1x, nem a meta de 3x. Nenhum caminho foi promovido
ao produto; o Main e o provedor de produção continuam com seus contratos.

Foi implementado um caminho privado que prevê um prefixo sem alterar a
CPU/RAM, executa esse prefixo quando seu instante de conclusão já foi
aceito pelo Core e recebe estado nativo agregado. RAM e MMIO coincidiram
com a referência do mesmo grafo. A previsão parcial reduz agendamentos,
mas não remove as fronteiras nativas e de periféricos necessárias ao ganho
de quase uma ordem de grandeza que ainda falta.

Aproveitar o recibo agregado na próxima arquitetura. Não ampliar este
decodificador para outras ISAs ou periféricos antes de superar 1x. O próximo
protótipo deve executar nativamente até uma fronteira real de I/O, com
estado privado reversível e resolução no instante aceito, em vez de manter
uma segunda implementação crescente de previsão de instruções no Core.
O [plano de 3x](PLANO_IRQ_3X.md) e a auditoria integral continuam ativos.

## O que mudou no experimento

`irq_readonly_plan.hpp` usa somente cópias locais de registradores e um
journal limitado de bytes previstos. Não escreve na RAM nem executa
callbacks de periféricos. Interrompe a previsão antes de operações
desconhecidas, branch, WFI, IT e acessos sem backing autorizado. Suporta um
subconjunto Thumb de transferências e operações simples, incluindo MOV
imediato de 32 bits e MRS IPSR encontrados no firmware real do ensaio.
A execução arquitetural continua no TCG; não foi criado outro backend ISA.

O driver privado limita o prefixo pelo primeiro evento do Core, incluindo
quiet, e pelo prazo nativo consultado. Agenda a conclusão sem adiantar o
estado guest durante a previsão. No primeiro protótipo o caminho de
skip-empty-pump quase sempre pulava a oportunidade de planejar. A v2 passou
a planejar também no fim de um run concluído, antes de rearmar o próximo
ciclo unitário. A v3 ampliou os dois casos de instrução realmente usados e
memorizou recusas: uma recusa lembrada só força stepping unitário, nunca
autoriza um lote com código/registradores diferentes.

O recibo experimental junta o retorno checked, contador absoluto, snapshot
de idle/clock/deadline, 16 GPRs, xPSR e flags de interrupção pendente. Os
campos vêm da unidade dona nativa, sem copiar layouts QEMU para o Core.
A API checked v2 existente permanece intacta. A DLL privada adiciona
`lq_test_irq_run_receipt` no ordinal 206; não é capability de produção.

O Core aproveita o contador do recibo durante a contabilização daquele
run e reutiliza registradores amostrados enquanto válidos. Mutações
externas invalidam esse cache depois da verificação da thread dona. Runs
normais também o invalidam. O planejamento logo após run pode usar o
snapshot de prazo do mesmo retorno; outros pontos consultam o estado
nativo novamente. Serviço continua usando seu caminho anterior e funciona
como controle, sem aceleração pelo novo recibo.

Uma falha de amostragem depois do run é um campo explícito do recibo.
O Core encerra a execução com erro; não interpreta isso como recusa sem
progresso e não repete silenciosamente um run que já executou instruções.

## Medições pareadas

Quatro campanhas de sete pares por backend, 28 janelas por campanha:

| Variante | Exclusivo, mediana | Razão pareada contra referência | Serviço, mediana |
|---|---:|---:|---:|
| v1, previsão inicial | 0,281388x | 0,956208 | 0,304420x |
| v2, planejamento no fim do run | 0,249916x | 0,853178 | 0,301197x |
| v3, prefixo ampliado e recusas memorizadas | 0,344690x | 1,174560 | 0,299723x |
| v3 + recibo agregado | 0,357394x | 1,214867 | 0,304178x |

São **112 janelas medidas**: cada uma entrega 100 ms virtuais e 10.000
interrupções após 100 ms de aquecimento, com afinidade CPU4 restaurada no
fim. Ordem referência/candidato alternada, clock racional, idle-horizon e
skip-empty-pump ligados, modo livre, sem profiling, validação GDB adicional
ou compilação concorrente. Os fatores das execuções com trace/conferência
não são resultados de throughput.

O relógio e os ciclos são os do modelo do emulador, não uma certificação
de ciclos físicos ou temporização de silício do STM32F411.

Cada razão é calculada contra a referência da própria campanha. Não há
comparação pareada direta entre v3 e recibo: não atribuir automaticamente
toda diferença entre essas duas medianas apenas ao recibo. O controle em
serviço permaneceu aproximadamente em 0,30x e suas pequenas variações não
demonstram aceleração estável.

Os contadores da vida inteira do driver, incluindo aquecimento/startup,
registraram na v2 180.010 tentativas de previsão, 19.999 lotes e 59.997
unidades previstas. A v3/recibo registrou 120.010 tentativas, 20.001 lotes e
119.999 unidades. São contagens de planejamento, não contagens isoladas
da janela medida nem de todos os runs nativos. Cada lote previsto teve um
run correspondente no fixture. O prefixo recorrente cresceu de três para
seis instruções.

0,357x ainda exige aproximadamente **8,4 vezes** mais vazão para chegar
a 3x. O ganho observado não justifica declarar resolvida a regressão de IRQ.

## Oráculos e controles

Em cada campanha, as execuções funcionais separadas compararam toda a RAM
nos pontos de aquecimento/fim e todas as linhas de MMIO, com instante,
endereço, direção, largura e valor, nos dois backends. A conferência adicional
do recibo foi feita no exclusivo: a cada retorno, os 16 GPRs e xPSR foram
comparados com os getters GDB antigos, e contador e os campos do relógio/
idle/deadline com consultas nativas separadas. Não é uma comparação de
todos os registradores contra o estado da referência em cada instante.

O mesmo modo verificou tamanho inválido, saída nula e CPU nula: recusas
preservam o buffer sentinela e não avançam o contador guest. Um provedor
mutante altera somente o R7 amostrado, deixando o guest intacto. O cliente
foi recusado com `aggregate register sample differs from GDB`. Isso impede
que um recibo errado seja aceito apenas porque R7 não afeta o contador IRQ.

Um teste C++ próprio, compilado por GCC, verificou que a previsão não altera
RAM/flash/registradores, que stores previstos alimentam loads posteriores
no journal, incluindo bytes/halfwords, e que MMIO, IT, WFI, branch, alinhamento
e instruções não suportadas interrompem a previsão. Não é certificação ISA.

Os 205 exports/ordinais anteriores e os imports foram comparados ao provedor
v9 e preservados nas DLLs normal/mutante; ambas têm o único export privado
adicional no ordinal 206. Cada DLL recompilou duas unidades, reutilizando
720 objetos conferidos. Não houve rebuild completo nativo nem novo Main.
O coletor do computador permaneceu ativo; não se publica sua telemetria.

## Limites e tentativas preservadas

O fixture é fechado, com uma MCU e memória emprestada controlada pelo teste.
Não certifica entradas estrangeiras tardias, observadores arbitrários,
DMA concorrente, MPU, exceções gerais, multicore ou qualquer circuito
contínuo. Todos os candidatos usam o mesmo grafo atual do Main, incluindo
os headers pendentes de compartilhamento gerenciado. Não é comparação
direta com o HEAD publicado nem aprovação daquelas mudanças pendentes.

A primeira preparação nativa recusou a premissa de que o fonte composto
fosse apenas o arquivo base acrescido no fim: já havia inserções de
checkpoint. A composição válida preserva integralmente os fontes nativos
conferidos pelo manifest e acrescenta somente os includes experimentais.
A primeira build do cliente de recibo foi substituída para colocar a
invalidação do cache depois da checagem de owner e incluir recusas negativas.

O primeiro cliente negativo não substituiu o objeto de entrada no linker
por uma diferença entre caminho curto e caminho resolvido do Windows. Foi
rejeitado como preparação inadequada, sem aceitar sua falha genérica como
prova. A v2 resolveu os caminhos, exigiu uma substituição exata e encontrou
o diagnóstico específico de divergência GDB. Todas as tentativas ficaram
preservadas no workspace.

## Evidência

[Manifesto](execucao/r10-irq-frontier-receipt/manifesto.json) e
[pacote textual](execucao/r10-irq-frontier-receipt/evidencias.zip): 249
entradas, SHA-256
`70496f24ebe97cdd003456dee561d89c5805dea6c7b20f7311e34957c8b8ef51`.
Incluem as 112 janelas, estados/traces funcionais, controle negativo,
metadados de superfície, fontes próprios gerados e comandos/recibos.
O publicador recalcula medianas/razões e confere os hashes, RAM e MMIO.
Não contém DLLs, objetos, SDKs ou dados do monitor do computador.

Os scripts atuais evoluíram depois de algumas builds iniciais. Os recibos
preservam os hashes originais; o pacote arquiva os fontes gerados exatos e
as revisões atuais das ferramentas, sem alegar identidade entre elas.
O publicador verifica a disposição da campanha original; não executa novas
medições. Reproduzir builds em diretórios novos usando
`build_irq_frontier_experiment.py`, `build_irq_run_receipt.py` e
`build_irq_receipt_experiment.py`, seguidos por
`test_irq_frontier_experiment.py`. O modo `--verify-receipt` exige
`--functional-only`; throughput usa somente a DLL normal, sem esse modo.
