# Executor vivo no runtime gerenciado — R10

Atualização posterior: o [tratamento opcional de falha](FALHA_PRE_EVENTO_R10.md)
eliminou o término abrupto do controle sem replay no piloto, com liberação nativa
confirmada. Os números abaixo preservam a campanha histórica desta composição.

## Resultado

A composição privada passa pelo CheckedRuntime real e pelo grafo atual do Main:
periféricos usam RAM aceita gerenciada; a CPU usa backing privado; publicação de
páginas, contador agregado, ingresso versionado e recuperação automática
pré-evento funcionam juntos. Não houve ativação geral no produto.

Com referência gerenciada no mesmo provedor, IRQ100k atingiu **0,326980x**, razão
pareada mediana **1,102541**: ganho de 10,25%. Sete pares por backend, 28 janelas.
O serviço, onde o executor vivo fica desligado, marcou 0,301142x e razão 0,975546.
Essa oscilação do controle limita a precisão de atribuir ganhos a cada peça.
O resultado continua distante de 3x e não certifica nem 1x.

| Composição | Exclusivo | Razão pareada | Serviço de controle |
|---|---:|---:|---:|
| Primeira integração gerenciada | 0,301243x | 1,017983 | 0,300730x / 0,973836 |
| Final, proteção de mutações e diagnóstico fora do laço | 0,326980x | 1,102541 | 0,301142x / 0,975546 |

Os ensaios tiveram referências próprias. A diferença entre eles não isola
causalmente a consulta de ambiente: inclui correção da invalidação de inputs,
checagem independente do prefixo recuperado e variabilidade entre campanhas.
O antigo 0,332550x do piloto com ponteiros brutos pertence a outra composição;
não é referência contemporânea para afirmar regressão deste runtime.

## Combinação implementada

O helper resolve buffers depois dos vínculos gerenciados. O acesso nativeView
fica dentro do runtime já autorizado; não foi criado acesso público a ponteiros
gerenciados. Leituras do benchmark usam cópias no worker dono.

O controlador conserva mapas aceitos; a CPU mapeia clones privados com aliases.
O executor publica páginas tocadas. Escritas pendentes do barramento passam
pela sincronização aceita/privada e invalidação de código. IRQ usa ingresso
versionado. Ambas conservam a invalidação do domínio de entrada do Core.

O hook pré-evento reconhece o próprio Timer da CPU. Para outro evento, resolve
o futuro antes da ação, materializa somente conclusões anteriores ao ns do
evento, atualiza contador/clock do driver e rearma a CPU atrás da fila existente.
O driver calcula separadamente quantos ciclos devem ser recuperados e recusa
replay omitido. Empates continuam pertencendo à entrada antes da CPU settled.

A opção diagnóstica é lida uma vez ao criar o helper. Não há consulta de ambiente
no planejamento repetido. Conferência separada de contador/clock é habilitada
somente nos processos diagnósticos, fora das medições de throughput.

## Validação e limites

Quatro processos funcionais comparam RAM completa, 17 registradores, contador,
clock racional e todas as linhas/timestamps de MMIO em exclusivo e serviço.
As 28 janelas usam binários sem tracing/conferência diagnóstica, sem compiladores
concorrentes. O monitoramento do PC foi preservado.

Dois processos inserem entrada depois de abrir o futuro: prefixo zero e positivo.
O produtor consulta a CPU recuperada, sincroniza escrita com bytes inalterados
na RAM e publica IRQ inativa; confere revisões e estado final/MMIO contra a
referência. O controle sem replay é detectado pela checagem do driver, antes da
ação. Não é ensaio do controlador DMA STM32 completo. A matriz anterior de
entradas alteradas, aliases e frequências permanece em
[recuperação de ingresso](RECUPERACAO_INGRESSO_R10.md).

O controle diagnóstico registrou **0 ciclos recuperados contra 1 esperado**,
sem executar a ação da entrada. O processo mutante terminou com 0xC0000409;
isso comprova a recusa instrumentada, não um tratamento de falha com saída
limpa. Recuperar/encerrar esse caminho sem término abrupto é pendência antes
de qualquer promoção. As duas execuções funcionais normais concluíram shutdown.

Autoriza-se somente um MCU Cortex-M4F em circuito fechado. Instala um único hook,
sem coordenador multi-MCU; serviço usa stepping comum. Solver, comandos fora da
fila, ponteiros brutos, debug dinâmico, troca de frequência durante futuro,
reset e teardown com falha exigem integração própria antes de promoção.
Falha do hook impede a ação, mas não repõe automaticamente o evento retirado.
Não há lease assíncrona geral sobre produtores/observadores.

Reutilizou-se o Main reconstruído anteriormente com cache de desenvolvimento,
recompilando cinco unidades privadas por configuração e mantendo o provedor
nativo de ingresso anterior. Não é build limpo nem rebuild nativo. Os dois
headers pendentes de memória compartilhada entram no grafo por hash e são
preservados como inputs de evidência; não foram incluídos nesta mudança.

## Próxima composição para velocidade

Em 200 ms virtuais de IRQ100k aparecem cerca de 20 mil blocos aceitos, 180 mil
unidades previstas e 60 mil execuções unitárias. Ainda há trabalho repetido por
IRQ fora dos blocos. Chegar a 3x exige aproximadamente **9,17 vezes** o throughput
atual: 3,33 µs reais por IRQ, frente a 30,58 µs neste ensaio.

Próxima investigação: identificar por PC/motivo as execuções unitárias, medir
consultas/callbacks/agendamentos e combinar recibo nativo com estado necessário
ao próximo planejamento. Testar redução conjunta de getReg/queryIdle/retornos
e eventos intermediários, preservando fronteiras MMIO/IRQ/observação. São
hipóteses a medir, não ganhos contabilizados. Não remover invalidação de código
nem esconder eventos para aumentar artificialmente o fator.

Contrato global preservado: 1 segundo real representa 3 segundos virtuais a 3x,
frequências configuradas mantidas; modos 1/1,5/2/2,5/3/livre para MCU, FPGA, CLP,
áudio e gráficos, com todos os eventos/amostras nos tempos virtuais corretos.
Sete plataformas, fidelidade, lifecycle/soak/RSS e SDK/fontes/notices/CI/
distribuição continuam na auditoria integral. Meta ativa.

## Evidência e reprodução

[Manifesto](execucao/r10-managed-live-v1/manifesto.json) e
[arquivo textual](execucao/r10-managed-live-v1/evidencias.zip): fontes privados,
recibos, comandos, logs, estados e tentativas anteriores. Sem DLL/OBJ, SDK
externo completo ou logPC.csv. Não constituem pacote autossuficiente.
São 177 entradas textuais, SHA-256
`55028bc2196cef83e03e100e913c3c0686c117bdd2130a4913ebbca2f65be2ea`.

Python sem -O, diretórios novos e recibos íntegros do Main/provedor de ingresso.
Máximo de dois compiladores ao todo; finalizar compilações antes de medir.

```powershell
python -B engine/integration/qemu-static/build_irq_managed_live.py --core <main-report> --output <workspace/candidate-v3>
python -B engine/integration/qemu-static/build_irq_managed_live.py --baseline --core <main-report> --output <workspace/baseline-v2>
python -B engine/integration/qemu-static/test_irq_live_experiment.py --build <workspace/candidate-v3/report.json> --baseline <workspace/baseline-v2/report.json> --reference <fixture-report> --provider <ingress-fast-provider.dll> --output <workspace/campaign-v2> --pairs 7
python -B engine/integration/qemu-static/build_managed_live_control.py --build <workspace/candidate-v3/report.json> --output <workspace/control-v1>
python -B engine/integration/qemu-static/test_managed_live_late.py --build <workspace/candidate-v3/report.json> --campaign <workspace/campaign-v2/report.json> --native <ingress-native-report> --control <workspace/control-v1/report.json> --output <workspace/late-v3>
python -B engine/integration/qemu-static/publish_managed_live.py --experiment <workspace> --main <main-report> --native <ingress-native-report> --output <evidence-new-directory>
```
