# Admissão de trabalho da CPU sem locks para fila vazia

Atualização posterior: o [replay relocável do perfil v2](PACOTE_REPLAY_PROPRIO_R02.md)
concluiu a reconstrução de 722 unidades sem objetos nativos reutilizados
e passou novamente nos 147 processos do corpus. A medição incremental
descrita abaixo permanece distinta dessa reconstrução completa.

O caminho contínuo preserva a fronteira de um ciclo do circuito. Em vez
de ampliar o grant, esta mudança evita adquirir BQL e o mutex da fila de
trabalho quando a consulta atômica `cpu_work_list_empty(cpu)` indica fila
vazia. Quando há trabalho, `process_queued_cpu_work()` continua executando
sob BQL antes da preparação icount. A alteração de produto está restrita
a esse guarda em `engine/cpu/tcg/arm_slice.c`.

A consulta usa a API atômica existente do QEMU. Não se lê a fila diretamente
nem se substituem seus locks no caminho não vazio. Enfileirar trabalho
continua chamando o mecanismo existente de kick da CPU. O processamento
anterior também tinha um intervalo entre sua última consulta da fila e a
entrada no guest; não havia garantia de executar antecipadamente qualquer
trabalho enviado no futuro por outra thread.

## Comparação funcional e de desempenho

A referência é a [reconstrução completa de recuperação/cache64](ATUALIZACAO_FONTES_PROPRIOS_R02.md),
SHA-256 `6fdd148776a97467ee8dc0d8a6c71ff0a091f5d34f029dd445b96aecbfdd9e16`.
A candidata recompilou uma unidade própria e reutilizou 721 objetos
protegidos; não é outra reconstrução limpa. As dependências foram obtidas
do comando de compilação efetivo. A DLL sem sondas tem SHA-256
`95a08b301e18e6309ad907993a3353e6c8f94c0bb47877962d8cfb53be1596c2`.

Quatro traces exclusivo/serviço mantiveram MMIO e RAM idênticos. Passaram
sete corrupções de trace e quatro firmwares com contador incorreto.
Preservados os 203 exports e sua ordem, os 22 imports e os metadados de
recurso Windows. Os exports privados da sonda não integram essa DLL.

Foram 14 pares por caminho, 56 janelas no total, alternando a ordem das
variantes e dos caminhos. Todos confirmaram 10.000 IRQs em 100 ms virtuais
medidos após 100 ms de aquecimento, afinidade restaurada, fechamento
concluído e profiling desligado. Não houve compilação durante as janelas.

| Caminho | Mediana referência | Mediana candidata | Mediana da razão pareada | Pares mais rápidos |
|---|---:|---:|---:|---:|
| Exclusivo | 0,291604x | 0,297319x | 1,019192 (+1,92%) | 12/14 |
| Serviço | 0,291912x | 0,295729x | 1,015089 (+1,51%) | 10/14 |

As medianas dos dois blocos de sete pares melhoraram em ambos os caminhos.
Todos os pares, inclusive os piores, ficam no relatório. O ganho é modesto
e observado neste fixture/host; não é previsão universal nem correção da
regressão histórica de 1,11x/1,71x. IRQ100k permanece abaixo de tempo real.

## Trabalho pendente e chegada após a consulta

Uma DLL diagnóstica separada instrumenta somente o fonte próprio do slice.
A sonda cobre fila vazia, callback pendente antes da consulta e callback
enviado por uma thread Windows distinta depois da consulta vazia. O owner
espera essa thread terminar antes de prosseguir para a preparação icount,
tornando a posição de injeção reproduzível. O callback exige BQL, owner
correto e CPU não executando; escreve R0=42. O programa guest soma um,
e o cliente verifica R0=43, PC, ciclos e instruções, além do fechamento.

No caso de chegada após a consulta, o primeiro slice de um ciclo não
consumiu ciclos guest; o seguinte processou o callback. A fila não foi
perdida. O controle negativo força uma resposta vazia apesar de haver
trabalho: o cliente detecta a ausência do callback, restaura o processamento
normal e fecha os handles antes de devolver o código de rejeição.

Passaram **32 casos**: relógios legacy/rational × caminhos exclusivo/serviço
× quatro modos de fila × grants iniciais zero/um. Incluem **oito controles
negativos** e **oito chegadas por outra thread após a consulta**. O grant
zero executou o trabalho já pendente sem consumir instruções ou ciclos
guest; o grant seguinte confirmou o efeito do callback. A série inicial
mais restrita e seus fontes foram preservados antes dessa ampliação.

Também passaram os **147 processos do corpus**: 20 clientes, 12 Scheduler,
48 Arduino SAM e 67 HAL F411. As comparações conservam todos os bytes,
exceto o tamanho esperado do cache no registro de fechamento e o contador
diagnóstico de tentativas do cliente idle já documentado. O driver
histórico é vinculado a seu snapshot pelo hash exato, sem ser executado.
Esses clientes existentes não foram recompilados pelo replay do corpus.

## Perfil reconstruível

`native_owned_update.py --cpu-work-guard` prepara o perfil fechado
`arm-service-recovery-cache64-workguard-v2`, com cinco fontes próprios.
Ele preserva os quatro payloads de recuperação/cache64 e acrescenta a
transformação exata de `arm_slice.c`, a partir de um snapshot com hash
fixo. O driver continua recebendo `--owned-update PERFIL/owned-update.json`.
O perfil v1 anterior segue aceito sem alterar seu manifesto.

Passaram 13 controles negativos e relocação do perfil v2, além dos dez
controles de compatibilidade do v1. Os controles adicionais recusam a
remoção do processamento, um guarda sempre falso e adulteração da referência,
mesmo com hashes recalculados. Os cinco payloads v2 coincidiram byte a byte
com os fontes da candidata medida, conforme `profile-equivalence.json`.
SHA-256 do novo manifesto:
`d57e6c1a73e3ced87f82c13062c89d90e785e6bbeca9787d63b05b5fa7371ec3`.

Esta equivalência não é execução de um novo build completo v2 de 722
unidades. A reconstrução completa anterior e a derivação de uma unidade
permanecem distintas. O verificador de build completo agora informa a
quantidade efetiva de payloads do perfil, quatro ou cinco.

## Evidência publicada

O [manifesto](execucao/r10-fila-cpu-vazia/manifesto.json) e o
[arquivo textual](execucao/r10-fila-cpu-vazia/evidencia-texto.zip) conservam
**288 entradas**, com fontes próprios, perfil e seus snapshots, comandos,
hashes, relatórios e logs funcionais. Excluem corpos de terceiros, SDK,
binários e stdout de compilação, além de logs e telemetria do PC.

SHA-256 do ZIP:
`4b61785b8963ce6c1deef0735d5c1ac09bf3dccb8dcb70f8e72e6e856f3d9329`.

## Limites restantes

Não há mudança de ABI, grants, resolução temporal, timestamps, eventos,
timer allowance ou regras de replay. A DLL instalada não foi
substituída. As sondas não são distribuídas no provedor de produto.
As chegadas concorrentes ensaiadas são posições determinísticas, não uma
prova exaustiva de todas as corridas de mapeamento, reset e lifecycle.

Continuam abertos o reinício/unload nativo, fidelidade e periféricos das
sete plataformas, IRQ100k em tempo real, desempenho global dos fatores
1,00x–3,00x/Livre com FPGA/CLP/áudio/gráficos, soak prolongado,
reconstrução independente, SDK/fontes/notices/licenças/CI e distribuição.
A auditoria integral permanece ativa.
