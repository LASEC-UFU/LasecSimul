# Entradas tardias na fila do Core após checkpoint privado

Um checkpoint privado da CPU não pode apagar entradas que chegaram depois
de sua abertura. Esta campanha verifica esse requisito com a DLL nativa,
`CheckedCpuSession`, o Scheduler real e produtores que enfileiram trabalho
por outra thread. **Passaram 72 processos**: 18 novos casos e 54 regressões.

O resultado cobre a fila e a fronteira de aborto já implementadas. Não cria
uma reserva contínua, não aumenta grants do produto e não mede throughput.
O produtor de RAM representa o mecanismo de escrita em memória mapeada;
esta campanha não executa o periférico DMA completo do STM32 nem certifica
a integração de todos os produtores de `SimulationSession`.

## Experimento

O firmware próprio configura a IRQ externa 5 e SysTick, executando 17
instruções até o início da comparação. Seu laço lê uma palavra em SRAM + 64,
usa esse valor na acumulação de R0 e escreve o resultado em SRAM. A IRQ
externa incrementa R7 e escreve um registrador MMIO do host; SysTick
incrementa R6.

Há três modos, cada um executado em um processo novo:

1. Referência: sem especulação, uma instrução por callback de CPU.
2. Probe: abre checkpoint na fronteira aceita, executa 80 instruções
   privadas e depois recebe os produtores na fila do Scheduler. Aborta e
   repete a execução aceita com uma instrução por callback.
3. Cancel: repete o probe e, enquanto o checkpoint continua ativo, a thread
   produtora também solicita `requestExit`. A execução aceita deve chegar ao
   mesmo resultado. Isto não equivale a ensaiar Stop completo da aplicação.

Os produtores são enfileirados nos três modos pelo mesmo ponto da ordem
FIFO. Nos modos especulativos, chegam depois que CPU e RAM privadas já
passaram pela primeira fronteira de entrada, enquanto o tempo do Core ainda
é zero. Não há chamada nativa de IRQ pela thread produtora: ela agenda a
publicação para a dona no instante virtual correto.

Nas bordas de CPU relativas 41 e 83, a fila executa:

- publicação da IRQ externa;
- escrita da palavra de entrada em RAM e invalidação da região nativa;
- observador quiet, que lê a palavra nova antes da instrução daquela borda;
- callback settled da CPU, admitindo a próxima instrução.

O observador verifica que o contador de instruções ainda está em 40 ou 82.
O valor escrito no segundo evento também precisa chegar a R3, demonstrando
que o firmware consumiu a entrada. O checkpoint é restaurado antes dessas
publicações; a fila não é restaurada junto com CPU/RAM.

## Verificação dos traces

Cada processo produz **393 registros**: 384 estados de CPU, duas publicações
de IRQ, duas escritas em RAM, duas observações quiet, duas saídas MMIO e um
estado final. São registrados todos os 16 registradores, tempo próprio,
fase e instante do Core em cada estado de CPU, além dos 80 primeiros bytes
de RAM. Os observadores quiet e o estado final incluem os 128 KiB completos.

O driver compara os arquivos binários **byte a byte**, por frequência,
entre os três modos e os dois compiladores. Um decodificador também confere
contagens, ordem FIFO, dados recebidos, bordas arredondadas para ns e fase
racional reduzida. Há nove controles negativos do decodificador: trocar
IRQ/RAM na FIFO, alterar fase e perder a escrita de RAM, em três frequências.
Esses controles são verificações em Python, não processos adicionais.

| Frequência | Ciclos finais | Tempo final do Core | Tempo próprio, ps | Fase | IRQ externa / SysTick / MMIO |
|---|---:|---:|---:|---:|---|
| 12 MHz | 401 | 32.000 ns | 33.416.666 | 2 | 2 / 3 / 2 |
| 16 MHz | 401 | 24.000 ns | 25.062.500 | 0 | 2 / 3 / 2 |
| 168 MHz | 401 | 2.285 ns | 2.386.904 | 16 | 2 / 3 / 2 |

O Core usa origem relativa após as 17 instruções de configuração. O tempo
próprio é absoluto nesse domínio nativo; as duas colunas não devem ser
igualadas diretamente. Os valores são do modelo nominal de uma unidade
por instrução, sem alegação de ciclos físicos do silício.

## Reprodução e evidência

```text
python -B engine/integration/qemu-static/test_causal_inputs.py \
  --native <relatorio-sdk> --checkpoint <relatorio-checkpoint-core> \
  --fence <relatorio-barreira-scheduler> --vs <Visual-Studio-BuildTools> \
  --output <nova-campanha>
```

Aceita: `campaign-v3` na raiz indicada por
`%TEMP%/lqemu-causal-inputs-current.txt`. `campaign-v1` passou com uma carga
que ainda não consumia a palavra de RAM. A v2 reforçou essa dependência e
parou no decodificador: sua fórmula de fase não considerava a redução da
fração pelo MDC. A v3 corrigiu a fórmula e passou toda a comparação.

Cada compilador recompilou só o novo cliente. Session, Service e Scheduler
foram reutilizados da campanha anterior após verificar fontes, includes,
compiladores e objetos. Não houve rebuild nativo nem ligação com layout de
Scheduler diferente. As 54 regressões reutilizaram seus executáveis aceitos.
Foi usado um compilador por vez; o logger do computador foi preservado.

O [manifesto público](execucao/r10-causal-inputs/manifesto.json) acompanha
**79 entradas textuais**, incluindo os três traces decodificados. Snapshots
binários, DLLs, objetos, corpos do SDK, stdout de compiladores e telemetria
do PC ficam fora do ZIP. SHA-256:

```text
cd2abdaed777334ea89102619b9c3933b647bb4a0cb0cdaf56757e62e2c0d164
```

## O que permanece aberto

A entrada aqui é aplicada depois do descarte imediato do probe. Ainda não
há CPU futura mantida enquanto o Core percorre o intervalo, reserva de todos
os escritores/leitores, aceitação atômica de lotes nem tratamento integrado
de DMA real, duas CPUs, FPGA, CLP, áudio e gráficos. A barreira continua
exigindo que o callback não publique seu estado privado.

O próximo protocolo precisa vincular a validade do lote aos produtores
reais, invalidá-lo antes da primeira entrada divergente e preservar todos
os observadores. Esta campanha fornece uma referência causal para comparar
essa integração. IRQ100k, velocidades/soak globais, sete plataformas e
fidelidade, lifecycle e SDK/fontes/notices/CI/distribuição continuam abertos.
A meta integral da auditoria permanece ativa.
