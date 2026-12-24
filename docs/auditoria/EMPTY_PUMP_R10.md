# Rearme sem pump vazio — experimento R04/R10

Atualização posterior: a [promoção do perfil exclusivo](PUMP_PADRAO_R10.md)
habilita o guarda corrigido por padrão após nova matriz de três modos,
incluindo a variável ausente. Os números e o padrão desligado descritos
abaixo pertencem ao experimento histórico original.

**Revisão posterior:** a [comparação de observadores](ORDEM_OBSERVADORES_R04.md)
encontrou uma diferença de FIFO com o guarda original deste experimento.
O código foi corrigido para considerar também eventos quiet. As medições
abaixo documentam a versão original; não são o aceite da versão corrigida.

O Scheduler checked exclusivo aceita `LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP=1`.
A opção permanece **desligada por padrão**. Após concluir uma instrução por
orçamento, pode rearmar diretamente na próxima borda em vez de executar um
pump no mesmo instante que apenas encontraria orçamento zero.

O guarda exige borda concluída igual ao instante atual, execução contínua,
ausência de erro/término, de evento loud no mesmo instante e de fronteira
pendente da placa. Serviço/coortes e admissão planejada AVR mantêm seus caminhos.
Não aumenta grants nativos nem antecipa MMIO; saída por MMIO preserva o rearme
anterior. Isso não implementa a suspensão pré-acesso discutida em
[FRONTEIRA_MMIO_R04.md](FRONTEIRA_MMIO_R04.md).

## Evidência

- [Core novo MSVC](execucao/r10-empty-pump-core/manifesto.json): 60 épocas C,
  264 casos Timer0, 60 GPIO, 32 IPC e 12 F411, com a opção ligada.
- [HAL](execucao/r10-empty-pump-hal/manifesto.json): 67 traces selecionados
  iguais à referência F411/F401, incluindo clock, IO e DMA.
- [SysTick](execucao/r10-empty-pump-systick/manifesto.json): 52 casos GCC/MSVC,
  16/12 MHz, fatores e origens; traces equivalentes entre modos de idle.
- [Entradas](execucao/r10-empty-pump-inputs/manifesto.json): 12 combinações
  de fator/origem e controle negativo que rejeita IRQ antes da tensão aceita.
  A opção foi herdada do ambiente da campanha; esse runner não a registra
  individualmente em cada comando.
- [Smoke](execucao/r10-empty-pump-smoke/manifesto.json): construção do cliente,
  contador negativo e execuções funcionais; não usado como medição de ganho.
- [Sete pares por frequência](execucao/r10-empty-pump-pairs/manifesto.json):
  mesmo executável, DLL, descritor e ELF em ambos os modos, alternados;
  CPU lógica 4, clock racional nominal 16 MHz, Livre, aquecimento de 100 ms.

| IRQ | Opção desligada | Ligada | Razão das medianas |
|---|---:|---:|---:|
| 1 kHz | 22,2544x | 24,1789x | +8,65% |
| 10 kHz | 2,5409x | 2,8272x | +11,27% |
| 100 kHz | 0,253713x | 0,283613x | +11,78% |

São 42 medições, sem profiling ou compilação concorrente, com contador exato
e afinidade restaurada. Durações medidas: 1 s, 500 ms e 100 ms virtuais,
respectivamente. Dois diagnósticos separados a 100 kHz observaram redução
de 260.002 para 160.002 eventos. O plano de energia permaneceu igual;
frequência efetiva e toda carga externa não foram controladas. Monitores
de diagnóstico do computador continuaram ativos, com logs privados.

Os manifests registram hashes dos inputs originais; `publication.json` vincula
os bytes de origem aos textos publicados, com caminhos locais substituídos.
Não foram publicados binários, código de fornecedores ou telemetria privada.

## Aceite ainda aberto

O ganho é experimental e condicionado a estas cargas. IRQ100k continua abaixo
de tempo real; não há comparação causal com 1,11x/1,71x históricos nem aceite
global de velocidades. Antes de habilitar por padrão, ampliar equivalência
para observadores, cancelamento e ordenação de eventos no mesmo instante.
Também faltam soak e os demais gates da auditoria: hardware/ISA/periféricos,
precisão física, comparação independente, distribuição e velocidades globais
com gráficos, áudio, FPGA e CLP. O objetivo integral permanece ativo.
