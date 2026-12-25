# Rearme sem trabalho no serviço de um core

O guarda de elisão do pump sem trabalho agora fica habilitado por padrão
também no serviço com exatamente um core. A seleção anterior continua em
`LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP=0`; `1` ou variável ausente habilitam o
guarda. O perfil exclusivo mantém seu padrão. Coortes com dois slots e a
admissão planejada AVR conservam seus caminhos.

A [comparação anterior](IRQ_CORE_BACKENDS_R10.md) encontrou 100.000 eventos
adicionais no serviço por janela IRQ100k. Esta entrega retira esses retornos
sob as mesmas guardas temporais do exclusivo. Não aumenta o grant de uma
instrução, não altera o clock guest e não elimina a conferência de contador,
relógio nativo e geração em `account()`.

## Fronteiras e validação

O atalho exige execução contínua, retorno normal por orçamento, trabalho
guest efetivamente concluído, ausência de erro/término, borda concluída igual
ao tempo aceito, nenhuma fronteira pendente da placa e nenhum evento devido
no instante atual — inclusive observadores quiet. Saídas MMIO/serviço e
trabalho pendente conservam o rearme anterior. A quantidade de slots da
época deve ser um; fechar um peer de uma época de dois slots não habilita
a elisão.

Passaram 960 cenários/2.880 processos GCC/MSVC no mesmo binário por
compilador, comparando desligado, ligado e padrão. Os traces do fixture
coincidiram também entre exclusivo e serviço: observadores comuns/settled,
Stop no progresso/enfileirado e pedidos de outra thread em preparação,
progresso, leitura MMIO e WFI, além de troca de clock com observadores.
Foram combinados 16/12 MHz, origens 0/123456789 ns e os seis fatores.
Cada processo confere contadores, PC/registradores, instante de Stop,
fechamento no owner e liberação dos buffers; os modos ligado/padrão tiveram
os mesmos contadores de eventos. O cenário de troca de clock usa a borda
12, comum inteira aos dois clocks, sem alegar cobertura de toda fase de RCC.

Oito controles negativos retiraram deliberadamente o despertar de
`requestStop()`. Os modos ligado e padrão rejeitaram a parada atrasada nos
dois backends/compiladores; o modo desligado permaneceu positivo.

A regressão adicional passou em 70 cenários/210 processos:

| Grupo | Processos | Escopo |
|---|---:|---|
| Coortes M4, GCC/MSVC | 132 | Dois clocks, MMIO/entradas, falhas de callbacks, cancelamento, SysTick/IRQ/WFI e três coortes por processo |
| Xtensa, MSVC | 72 | LX6/LX7, 24 cenários em três seleções, três épocas de circuito com CCOMPARE/pinos por processo |
| SAM3X, MSVC | 6 | Dois cenários Arduino ADC/IRQ37, duas épocas, 1x/Livre, origens e idle distintos |

O fixture SAM3X verifica seus dados ADC/IRQ/RAM e encerramento internamente;
a comparação externa de sua linha de sucesso não é um trace intermediário
completo. A matriz SAM inteira e equivalência de toda a memória desses
circuitos não foram demonstradas nesta etapa. Os testes de dois cores
validam o caminho preservado; a elisão continua desabilitada neles.

## Medição pareada

Foram 14 pares por compilador, 56 janelas sem profiling, na mesma DLL,
executável, ELF e descritor: TIM2 IRQ100k a HSI nominal de 16 MHz, Livre,
100 ms virtuais de aquecimento e 100 ms medidos. Todas as janelas confirmaram
10.000 IRQs; processos funcionais separados compararam os 128 KiB de RAM
byte a byte em 100/200 ms entre os backends e as três seleções do serviço.
Seis processos com firmware incorreto foram rejeitados pelo contador.

| Compilador | Desligado | Ligado | Mediana da razão de cada par | Pares mais rápidos |
|---|---:|---:|---:|---:|
| GCC | 0,256308x | 0,278344x | 1,087310 (+8,73%) | 11/14 |
| MSVC | 0,250802x | 0,281450x | 1,121701 (+12,17%) | 13/14 |

Nos primeiros/últimos sete pares, as medianas desligado → ligado foram
0,256341x → 0,278398x e 0,256275x → 0,278185x no GCC;
0,250712x → 0,282293x e 0,250892x → 0,279519x no MSVC.
As razões individuais variaram de 0,930121 a 1,247161 no GCC e de
0,938819 a 1,144222 no MSVC. Os quatro pares mais lentos foram preservados.

Quatro diagnósticos separados registraram, em ambos os compiladores,
260.002 → 160.002 eventos e 250.002 → 150.002 passos para as mesmas IRQs.
Seus tempos não entram nas medianas. O owner foi fixado na CPU lógica 4,
com afinidade restaurada; o plano de energia permaneceu igual. Frequência
efetiva, temperatura e toda interferência externa não foram isoladas.
O ganho observado não comprova taxa sustentada ou capacidade universal.

## Épocas de fontes e correções dos fixtures

O primeiro smoke do novo cenário de clock encontrou a republicação de
progresso por `setFrequency()` na mesma borda; o fixture passou a solicitar
a transação uma única vez. A tentativa rejeitada ficou preservada.

A regressão adicional encontrou expectativas antigas no fixture de coortes:
o driver duplicado já é recusado no construtor, e o antigo caso
`idle-refused` não encerra a execução atual como esperava. A recusa duplicada
foi reproduzida com a opção desligada e ligada. O fixture passou a conferir
a exceção específica e a cancelar na fronteira posterior ao WFI, exigindo
PC `0x108`, quatro unidades/instruções reais e Stop na borda seis. Os
oráculos iniciais de um ciclo idle adicional e de reflexão imediata do
estado de sleep foram rejeitados pelos diagnósticos e estão arquivados.
Os testes dedicados de idle/IRQ permanecem separados. O nome antigo de CLI
é um alias do cenário finito `frontier-cancel`; o campo legado
`lateStartRefused` foi mantido para os coletores, acompanhado de
`duplicateDriverRefused`.

As medições ficaram congeladas. Após corrigir o fixture, somente os clientes
de coorte GCC/MSVC foram compilados e ligados contra os mesmos arquivos de
bridge/runtime, sem alterar os builds ou repetir a medição. Os snapshots
anteriores e o fonte corrigido estão vinculados nos relatórios. O coletor
também corrigiu a consulta do hash da DLL Xtensa, que constava nos campos
de provider em vez do índice de artefatos; a tentativa anterior parou antes
de executar convidados. Treze fontes nativos próprios históricos foram
recuperados por bytes Git com os hashes exigidos pela DLL Xtensa congelada.
Isso não apresenta esse provedor como reconstruído dos fontes atuais.

Os builds Core foram copiados para diretórios novos. Ninja executou
19 passos GCC e 137 MSVC; ficaram byte idênticos 140/142 e 18/145 objetos
das referências, respectivamente. São contagens brutas de objetos copiados,
incluindo alvos além do benchmark, sem comparação semântica completa dos
objetos regenerados. Não houve reconstrução de provedores nativos ou rebuild
limpo de distribuição. No máximo dois jobs; compilações e testes sequenciais,
com todas as compilações do benchmark terminadas antes de cronometrar.

## Evidência e continuidade

O [manifesto](execucao/r10-service-empty-pump/manifesto.json) e o
[pacote textual](execucao/r10-service-empty-pump/evidencia-texto.zip)
preservam 4.274 entradas, incluindo as tentativas rejeitadas, comandos,
logs, fontes próprios e hashes. Não incluem executáveis/objetos, corpos de
SDK/QEMU ou telemetria privada do PC. Os relatórios distinguem os fontes do
fixture em cada época. O monitor do computador continuou ativo.

Reprodução pelos runners: `test_empty_pump_ordering.py --backend both`,
seu controle `--smoke --mode external-stop --control drop-stop-wake`,
`benchmark_core_irq_backends.py --compare-empty-pump` com os quatro alvos
de regressão e `verify_service_empty_pump_regressions.py`; os comandos
completos estão no pacote. `publish_service_empty_pump.py` valida e publica
as fases textuais em diretório novo.

IRQ100k continua abaixo de 1x. A causa da amostra histórica 1,714x, fatores
globais com FPGA/CLP/áudio/gráficos, sete plataformas/periféricos e fidelidade
física, lifecycle completo, soak/RSS, distribuição/CI e licenças permanecem
abertos. A meta integral da auditoria continua ativa.
