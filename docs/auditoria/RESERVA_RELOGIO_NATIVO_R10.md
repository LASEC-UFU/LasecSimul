# Reserva privada do relógio nativo

Implementada uma primitiva experimental de reserva em
`engine/cpu/tcg/clock_reservation.h` e `clock_reservation.inc`.
Ela foi compilada e executada numa composição privada do provedor ARM
aceito. Não está instalada no provedor do produto, não aumenta grants do
Core e não conclui o [contrato contínuo](RESERVA_CONTINUA_CONTRATO_R10.md).
A auditoria integral continua ativa.

## Comportamento implementado

`lq_tcg_clock_reserve` exige thread dona/BQL, uma CPU racional, slice
completado sem orçamento pendente, fila de trabalho vazia, nenhum timer
virtual agendado e relógios próprio/global iguais. Captura instante/fase,
invariantes de origem/taxa e dicas de escalonamento; cria token monotônico e
mantém qualquer hold de warp anterior. Ativa o mecanismo nativo existente
que permite executar adiante sem publicar avanço no global.

`lq_tcg_clock_resolve` valida token, contexto e invariantes antes de escrever.
Abortar restaura o relógio próprio e suas dicas de espera; confirmar publica
o próprio no global. Ambas as operações fecham apenas seu hold e invalidam
o token. Recusa deixa a reserva ativa e conserva seu estado. O chamador
precisa corrigir a precondição violada antes de resolver; fechar ou continuar
normalmente com reserva viva permanece proibido.

Os contadores de trabalho executado, atividade da CPU, registros, memória,
contador do runner e pedidos de cancelamento não são revertidos por essa
primitiva de relógio. O trabalho descartado continua custando CPU do host;
escondê-lo tornaria o diagnóstico de desempenho incorreto. Restaurar estado
guest e periféricos é responsabilidade da futura transação agregada.

A composição experimental também instala o gate
`lq_tcg_clock_reservation_publication` no começo de
`lq_tcg_clock_publish_completed_single`. `run` já chama a sincronização antes
e depois do lote: durante uma reserva válida, essa publicação precisa ser
adiada. O gate confere o domínio vivo e devolve erro se ele perdeu validade;
fora de reserva, o caminho anterior permanece. Esse enxerto é feito na
cópia privada de `clock_restore.inc` pelo driver, sem alterar o payload aceito.
Capturas públicas comuns continuam recusando especulação.

## Execução real e frações

Cliente próprio em `engine/tests/cpu_checked_clock_reservation_client.c`,
usando helpers do cliente de snapshots sem executar seu main. O hook de
teste privado despacha os comandos na thread dona a partir de `clock.get`;
ele não integra a API do produto e não pode ser distribuído como tal.

Em cada uma das três frequências:

1. Executar 337 instruções próprias que incrementam R0 e escrevem SRAM;
   salvar snapshot ARM e os 128 KiB de backing.
2. Reservar, executar mais 337 e verificar que só o relógio próprio avançou.
3. Pedir saída e abortar a reserva; conferir preservação dos campos nativos
   de cancelamento e recuperar instante/fase exatos. CPU, SRAM e contador do
   runner ainda estão no estado posterior, conforme o escopo da primitiva.
4. Carregar o snapshot existente agora no instante original, copiar o backing,
   invalidar a região e repetir as 337 instruções. R0, PC e todos os bytes da
   SRAM coincidem com a tentativa especulativa; o relógio termina no mesmo
   instante dessa tentativa, sem cobrança duplicada de tempo virtual.
5. Abrir outra reserva, executar 337, pedir saída e confirmar. A fronteira
   global adota instante e fase do próprio. Tentar resolver novamente o token
   é recusado, sem efeitos.

| Frequência | Início próprio/global, ps | Próprio especulativo, ps | Próprio após aborto, ps |
|---|---:|---:|---:|
| 12 MHz | 28.083.333 + 1/3 | 56.166.666 + 2/3 | 28.083.333 + 1/3 |
| 16 MHz | 21.062.500 | 42.125.000 | 21.062.500 |
| 168 MHz | 2.005.952 + 8/21 | 4.011.904 + 16/21 | 2.005.952 + 8/21 |

O global conserva o início nas três colunas. Ao final da segunda reserva,
1.011 ciclos guest aceitos correspondem a 1.348 instruções efetivamente
executadas, incluindo as 337 descartadas. Nenhum desses números é medição
de throughput ou de ciclos físicos do silício.

## Recusas e controles

Os três processos normais verificam 44 recusas cada, distribuídas entre duas
reservas: argumentos/contexto, thread estrangeira, CPU em execução, orçamento
pendente, índice inválido, timer pendente, reserva duplicada, token incorreto
ou consumido, mudança de bias/taxa/warp/global, fase inválida e perda do hold
ou da marca de especulação. As recusas de resolução comparam os campos de
relógio, contadores, orçamento, cancelamento e identidade da reserva antes
e depois. Os dois acessos da thread estrangeira são contados separadamente;
os contadores de checks de teste não são estado da transação.

O timer inserido pela fixture pode enviar um kick legítimo à CPU. A comparação
da recusa ocorre depois dessa inserção, conservando seu estado e o timer
pendente; não se atribui ao método recusado o efeito de outro produtor.

Cinco DLLs mutantes separadas foram rejeitadas por assertions ou pelo cliente:
omitir restauração própria, zerar fração, deixar de congelar publicação global,
aceitar token incorreto e limpar pedido de saída. Não são falhas ignoradas
da DLL normal. Os processos mutantes terminam deliberadamente com código
1 ou 71; só os processos positivos demonstram a drenagem/retirada normal.

Três processos adicionais executam o cliente anterior de snapshots na DLL
experimental, com o hook inativo. Conservam a semântica de `load` no presente
e a repetição que cobra tempo novamente. Isso evita trocar silenciosamente
o contrato existente para fazer o novo teste passar.

Total: **11 processos**, sendo três de reserva, três de regressão e cinco
controles por mutação; 132 recusas nos processos de reserva. Os três de
reserva completam 104 checks internos do hook cada. Esse total não inclui
replays do corpus completo, do Core, do editor ou de outras ISAs.

## Composição e rastreabilidade

Base principal SHA256
`8fa9ec1d86fb5f38cc3e6a65ec53f65b9485f8c235603153af34eeebe300b612`,
com 722 unidades aceitas. Cada uma das seis variantes recompila apenas a
unidade composta de relógio e reutiliza 721 unidades verificadas por hash.
Compilações e campanhas são sequenciais, um compilador por vez. O cliente
usa GCC com `-Wall -Wextra -Werror`. Não há campanha MSVC desta primitiva.

`test_clock_reservation_native.py` recebe `--native` (relatório aceito),
`--snapshot` (campanha de tempo anterior) e `--output` novo. Confere o grafo
aceito antes/depois, deriva o descriptor do relatório anterior, registra os
comandos e valida o fechamento de dependências das seis compilações. Nenhum
objeto, provedor, fonte ou SDK aceito é modificado. Os enxertos e mutantes
ficam em cópias próprias fora do checkout.

Evidência: [manifesto](execucao/r10-clock-reservation/manifesto.json) e
[ZIP com 26 entradas textuais](execucao/r10-clock-reservation/evidencia-texto.zip).
SHA256 do ZIP:
`810d2b155674bfbb2b84665fca09e05b3e84d398b3125619d86d1d24a18057c9`.
Inclui fontes próprios, comandos, fechamentos e logs funcionais. Exclui
DLLs/objetos/executáveis, corpos SDK/QEMU, stdout de compilação e logs do PC.

## Limites e próxima integração

A reserva exige exclusão real de todos os demais escritores e observadores;
o BQL e o token isoladamente não reservam o Core. Não cobre timers ativos,
SysTick/DWT em uso, MMIO, DMA, código em SRAM, peers, relógios independentes,
solver, entrada tardia, checkpoints agregados ou falha parcial de dispositivos.
Esses perfis continuam recusados ou sem API de integração, não aprovados
por estes testes.

O próximo trabalho é integrar a transação agregada com um domínio explícito
de CPU/controladores/memória e seus callbacks, antes de reservar produtores
reais do circuito e aumentar grants. Precisam ser cobertos timers/IRQ dentro
do intervalo, invalidação de traduções e aliases, lifecycle do token, Stop e
retirada em erros. A extensão de serviço/coortes não pode usar este estado
global de uma CPU sem novo contrato. As sete plataformas, fidelidade,
IRQ100k/velocidades globais, soak/RSS, lifecycle terminal e SDK/fontes/notices/
CI/distribuição continuam pendentes. Não houve promoção ou benchmark novo.

## Avanço posterior: checkpoint agregado

O [checkpoint ARM agregado](CHECKPOINT_ARM_AGREGADO_R10.md) compõe essa
primitiva com plano CPU/controladores e cópia da memória gravável, preserva
cancelamento e intercepta MMIO antes do dispositivo, ainda sem timers ativos.
Passaram 12 cenários normais nas três frequências, três regressões de load e
cinco controles por mutação, incluindo tradução obsoleta após restore de
código SRAM. É uma DLL privada: não promove o provedor, não aumenta grants
e não fecha reserva de produtores/observadores do Core ou os demais gates.
