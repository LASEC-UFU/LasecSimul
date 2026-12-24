# R08: ADC por software e sketch Arduino original no Core

**Correção posterior da evidência de idle:** o coletor desta versão usou
`LASECSIMUL_LQEMU_IDLE_FAST_FORWARD`, variável que o driver não consulta.
Os rótulos 0/1 do grupo Arduino não provam, portanto, a alternância real de
idle. Boot, dados, fatores, origens e bindings conservam seus resultados.
A [campanha de corpus/editor](SAM3X_ADC_CORPUS_EDITOR_R08.md) usa a variável
correta, repete os casos afetados e documenta a correção sem reescrever o
pacote histórico abaixo.

O descritor `sam3x8e-pio-clock-usb-adc.xml` acrescenta ADC ao perfil USB
anterior. Passaram 48 processos e 96 épocas do firmware Arduino:
`setup()`, interrupção elétrica em D22/PB26, leitura de
A0/PA16, `delay(3)` e desligamento do LED D13/PB27. O SDK fornece os caminhos
reais de inicialização, USB, GPIO, interrupções, ADC e tempo. Somam-se
118 processos/275 épocas das regressões anteriores e o contrato local do
ADC: 167 processos Core e 371 épocas no total, incluindo recusas esperadas
e controles negativos identificados. Este documento não encerra a auditoria.

## Implementação

O modelo C11 próprio `sam_adc.c` fornece conversões single-ended com ganho
unitário, resolução de 10/12 bits, canais externos 0..14, sequência numérica
ou programada por posições, canais repetidos, TAG, registradores de dados,
DRDY/EOC/OVRE/GOVRE, IRQ37 e proteção de escrita. Leituras de status/dados
têm seus efeitos próprios; LCDR limpa o EOC do último canal mesmo sem TAG.
Requisições recusadas preservam o objeto inteiro e o destino da leitura.

O instante da amostra é separado da conclusão: mudar a tensão após o fim
do tracking não muda o resultado em voo. Os prazos partem da mesma origem
da sequência, com arredondamento para cima, evitando acumular arredondamentos
por etapa. Tracking inicial se sobrepõe ao startup; tracking dos canais
seguintes se sobrepõe à conversão anterior. O perfil usa 20 períodos nominais
de conversão e o campo TRANSFER. Não afirma calibração física, ruído,
impedância de fonte, jitter ou precisão de silício.

Referência primária: [SAM3X/SAM3A Rev. C, capítulos 31, 43 e 45](https://ww1.microchip.com/downloads/en/devicedoc/atmel-11057-32-bit-cortex-m3-microcontroller-sam3x-sam3a_datasheet.pdf).

O PMC libera ID37 somente no descritor adicional; os perfis anteriores
conservam suas recusas. O Core usa os pinos físicos PA/PB correspondentes,
referência nominal de 3,3 V e entradas elétricas aceitas pelo Scheduler.
Entradas futuras permanecem pendentes. A entrega de todos os canais de
uma fase é atômica, antes da amostragem no mesmo timestamp. CHER retira o
drive/pull-up GPIO do pino apropriado, e CHDR devolve sua configuração.

ADC é o décimo módulo, sem mudar o enum/ABI existente. IRQ37 e os prazos
de tracking/conclusão entram nas interfaces comuns de IRQ e wakeup. O clock
do ADC só acompanha um candidato PMC confirmado. Uma mudança de frequência
ou corte de clock com conversão em voo é recusada explicitamente: a migração
de fase entre domínios ativos continua sendo um gate próprio. Reset de
binding limpa dados/status/prazos, mantendo a referência do perfil.

Temperatura, ganhos diferentes de um, offset/diferencial, janela de
comparação ativa, trigger de timer/PWM/externo, sleep/free-run e PDC ativo
continuam recusados. Configurar o estado desabilitado do PDC, como faz
`adc_init()` original, é permitido; isso não implementa DMA.

## Firmware e correção da testemunha

`build_sam3x_arduino.py --sketch` seleciona explicitamente um sketch próprio.
O padrão anterior permanece igual. São compiladas 57 unidades: 56 fontes
originais do SDK fixado e uma aplicação própria, com `USBCON`, CRT e
bibliotecas reais. O publisher compara os hashes relativos de todo o SDK
exportado com a campanha USB anterior. Os fontes Atmel/Arduino permanecem
externos ao pacote de texto; suas origens/hashes e as entradas ligadas
continuam registradas.

O primeiro sketch próprio, anterior ao ADC, já chegou ao setup e leu A0
como 512, mas falhou na sua suposição sobre o primeiro callback. O ISR do
PIO tinha status acumulado ao habilitar a interrupção; o callback ocorreu
com D22 baixo, antes da borda programada. O diagnóstico registrou duas
chamadas e erro 3, enquanto millis/delay e ADC já tinham funcionado.
Não se apagou esse status no modelo nem se alterou `WInterrupts.c`.

O SDK configura AIMER, ESR e REHLSR em acessos separados. O perfil conserva
o reset ELSR=0 da tabela de registradores Rev. C; a descrição textual da
mesma revisão também fala em edge por padrão. A fidelidade física dessa
transição de configuração/pending ainda requer oráculo de placa. Não se
mudou o valor de reset apenas para fazer o sketch passar, e esta campanha
não certifica equivalência de todos os detalhes de IRQ do PIO com silício.

O novo sketch próprio ignora o callback quando `digitalRead(22)` está baixo.
Assim ele conta a borda elétrica efetivamente testemunhada e usa a API
original sem uma limpeza especial no simulador. O ELF antigo e sua aplicação
permanecem preservados para as regressões das fronteiras ID40/ID37. Portanto,
o novo ELF não é anunciado como byte idêntico ao anterior; a mudança é apenas
da aplicação própria, não dos 56 fontes do SDK.

O teste também respeita a quantização da API: `delay(3)` mede avanço de três
contagens de millis; não promete 3.000 microssegundos completos a partir de
uma fase arbitrária do contador. O sketch original verifica tempo monotônico,
e a sonda exige avanço mínimo compatível com essa fase.

## Ensaios e reprodução

As cinco suítes portáteis dão a mesma saída em GCC/MSVC: PIO, PMC anterior,
clock USB, controle UOTGHS e ADC. O ADC contém 540 casos de tensão/canal/
resolução/origem com segunda conversão quente, 1.025 casos adicionais de sequência,
instantes de amostra/conclusão, overrun, status read-to-clear, reset e
recusas transacionais. As 16 seleções de startup, 16 de tracking e quatro
de transferência são exercitadas.

O contrato direto no adaptador confere dez módulos/103 pinos, IRQ37 de nível,
entrada futura retida, propriedade analógica do pino, restauração GPIO,
candidato de clock recusado e limpeza no próximo binding.

A matriz Arduino cobre fatores 1/1,5/2/2,5/3/livre, origens 0 e 123456789 ns,
modo exclusivo e serviço. Os traces MMIO/estado são iguais por
origem/modo/época nos fatores e nos dois rótulos de idle, sujeitos à correção
acima: ambos usaram o padrão do driver nesta execução. O publisher calcula o prazo de DRDY
a partir do MR/START efetivamente escritos pelo SDK e exige polling não
pronto antes desse prazo e conclusão posterior, dentro da tolerância de
leitura do firmware. Não é um retorno ADC imediato ou um valor constante
injetado no sketch.

As regressões repetem os 118 processos anteriores de USB, fronteiras Arduino,
PMC/PIO, SDK, IPC e AVR, com os descritores e ELFs anteriores. São 275 épocas;
o contrato USB anterior não cria uma época. Os controles deliberados de RAM
sem reset e as recusas ID40/ID37 conservam suas classificações anteriores.

A sonda Arduino usa uma fonte elétrica real de 1,65 V em A0 e exige retorno
ADC bruto 2048 / `analogRead()` 512, construtor/.data/.bss reais, setup/loop,
IPSR28 do callback, LED com carga de 1 kOhm, millis/micros/delay, mapas
retirados e geração crescente. Envenena RAM antes de cada binding e retém
as alocações durante inspeções, inclusive em falha. Polling de DRDY continua
executando; o trace retém suas transições para limitar o tamanho do log.

Comandos, em PowerShell, usando os relatórios aceitos de cada etapa:

```powershell
python engine/integration/qemu-static/build_sam3x_arduino.py --sdk <clone-fixado> --sketch engine/tests/fixtures/sam3x_arduino_adc_sketch.cpp --output <build-novo>
python engine/integration/qemu-static/test_sam3x_adc.py --usb <usb/report.json> --arduino <build-novo/report.json> --ipc <ipc/report.json> --output <smoke-novo> --smoke
python engine/integration/qemu-static/test_sam3x_adc.py --usb <usb/report.json> --arduino <build-novo/report.json> --ipc <ipc/report.json> --output <full-novo> --reuse-binaries <smoke-novo/report.json>
python engine/integration/qemu-static/publish_sam3x_adc.py --report <full-novo/report.json> --smoke <smoke-novo/report.json> --usb <usb/report.json> --arduino <build-novo/report.json> --output <pacote-novo> --diagnostic <probe/probe.log>
```

Compilações ficam limitadas a dois jobs totais, toolchains em sequência e
processos nativos em sequência. O build aceito anterior é copiado para uma
pasta privada; seu cache é preservado com nome UUID e a cópia é configurada
novamente. O build inicial atual reutilizou por hash 79/80 objetos comuns.
Uma tentativa diagnóstica anterior mudou a grafia/caminho do compilador e
causou reconstrução desnecessária dos objetos; ela não é a referência aceita.
A DLL ARM permanece reutilizada por hash, sem reconstrução das 916 unidades.

A primeira coleta integral parou depois de 127 comandos aprovados porque
linhas antigas de regressão não tinham o campo `epochs`. A correção deriva
esse número do resumo executado e confere os campos declarados quando
presentes. A retomada copiou os 127 logs, verificando hashes, comandos,
ambiente, fontes compiladas e binários, e executou os 40 comandos restantes.
Não houve nova compilação nem repetição desses casos. O script anterior,
os comandos de origem e o diagnóstico do primeiro sketch ficam preservados
no pacote. A única exceção de hash entre smoke e retomada é o próprio
coletor; seus fontes C/C++ e artefatos compilados permanecem idênticos.

Evidências: [manifesto](execucao/r08-sam3x-adc-arduino/manifesto.json) e
[pacote textual](execucao/r08-sam3x-adc-arduino/evidencia-texto.zip).

## Gates que permanecem abertos

Esta fatia não aceita o corpus Arduino inteiro, todas as bibliotecas,
temporização física do ADC, todos os modos do ADC, USB com host/enumeração/
endpoints/FIFO/DMA, demais IPs ou um produto Due completo. O fluxo específico
do novo descritor ADC pela fábrica/editor ainda requer sua própria campanha;
os aceites anteriores do componente experimental continuam com seus escopos.
IRQ37 em firmware nativo e o roteamento elétrico de sequências programadas
também precisam de seus próprios ensaios; o aceite correspondente desta
etapa é o contrato/modelo e o caminho Arduino numérico por polling.

Os fatores 1/1,5/2/2,5/3/livre verificam semântica de tempo virtual; não
certificam que o PC sustenta todos esses ritmos para qualquer firmware.
Lifecycle nativo global/restart/unload/rollback, fontes/distribuição/licenças
(incluindo os marcadores Atmel ainda pendentes), soak/RSS, desempenho
sustentado/IRQ100k, integração global FPGA/CLP/áudio/gráficos, clocks
independentes, hardware físico e as demais plataformas da auditoria seguem
abertos. A meta integral permanece ativa.

Avan?o posterior: [corpus ADC e editor](SAM3X_ADC_CORPUS_EDITOR_R08.md) valida IRQ37 no Cortex-M3, a sequ?ncia el?trica 7/14/0 e o descritor ADC no fluxo ordin?rio de f?brica/editor, com os limites finitos publicados. Tamb?m repete os casos de idle afetados pelo nome incorreto da vari?vel desta etapa.
