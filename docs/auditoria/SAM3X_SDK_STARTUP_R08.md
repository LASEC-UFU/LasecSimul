# R08: startup SAM/CMSIS publicado executado no Core

Marcos posteriores: [fábrica/IPC](SAM3X_IPC_R08.md) e
[editor/projeto portável](SAM3X_EDITOR_R08.md) integram este mesmo ELF ao
fluxo experimental de inserção, carga explícita e Stop/Start.

O perfil [PMC/PIO SAM3X](SAM3X_PIO_CLOCK_R08.md) executou o
`Reset_Handler`, `SystemInit`, `SystemCoreClockUpdate`, `system_init_flash`
e o linker Flash publicados no ArduinoCore-sam, sem alterar esses fontes.
O ensaio acrescenta uma aplicação C própria e handlers próprios de
PIO/SysTick; os vetores e a inicialização de segmentos são os originais.
Não é execução do `main`, `init`, variante ou sketch Arduino completos.

## Origem e composição

Foi fixado o commit [`790ff2c852bf159787a9966bddee4d9f55352d15`](https://github.com/arduino/ArduinoCore-sam/tree/790ff2c852bf159787a9966bddee4d9f55352d15).
O runner exporta os blobs desse commit com `git archive`, preservando
os bytes originais, e usa os headers de dispositivo SAM3X8E/CMSIS reais.
Não gera headers substitutos de registradores. Fontes principais:

- [Reset_Handler e tabela de vetores](https://github.com/arduino/ArduinoCore-sam/blob/790ff2c852bf159787a9966bddee4d9f55352d15/system/CMSIS/Device/ATMEL/sam3xa/source/gcc/startup_sam3xa.c).
- [SystemInit e cálculo de frequência](https://github.com/arduino/ArduinoCore-sam/blob/790ff2c852bf159787a9966bddee4d9f55352d15/system/CMSIS/Device/ATMEL/sam3xa/source/system_sam3xa.c).
- [Linker Flash do Due](https://github.com/arduino/ArduinoCore-sam/blob/790ff2c852bf159787a9966bddee4d9f55352d15/variants/arduino_due_x/linker_scripts/gcc/flash.ld).

O firmware foi compilado com ARM GCC, para Cortex-M3/Thumb, sem libc ou
startup substituto. As dependências do compilador e os 98 arquivos do
snapshot SDK têm hashes registrados. Os aliases gerados para vetores não
usados aplicam uma política de falha explícita; PIOB e SysTick possuem
handlers reais da aplicação de teste. Não se declara suporte aos outros
periféricos por haver um vetor apontando para o handler de falha.

O provedor ARM é o integral já aceito em `bb2778186`, SHA256
`e1c2c17c2ea091f483b3ca191d131f3971bdbb3f06f743360c8913e637ec3848`.
A biblioteca checked do Core continuou idêntica por hash. O novo cliente
foi ligado numa cópia privada do build; os diretórios aceitos permaneceram
intactos e o limite de compilação foi de duas tarefas.

## O que a execução demonstrou

Antes de cada execução, o host preencheu as duas SRAMs com `0xa5`.
O linker colocou os dados inicializados na Flash, com endereço de execução
na SRAM. O reset original copiou `.data`, limpou `.bss`, configurou VTOR
em `0x00080000` e chamou a aplicação com stack em `0x20088000`.
A aplicação verificou o marcador inicializado, a variável zero e o
`SystemCoreClock` inicial de 4 MHz. A aprovação depende dessas verificações;
o loader não recebe crédito pela inicialização feita pelo firmware.

O `SystemInit` original fez os polls reais de prontidão do PMC até chegar
a 84 MHz. Depois, a aplicação zerou `SystemCoreClock` e chamou
`SystemCoreClockUpdate`: o resultado voltou a 84 MHz a partir dos
registradores. O observador confirmou independentemente as frequências
nativas 12, 6 e 84 MHz. A contagem de polls e as transições de status são
registradas sem substituir leituras ou laços do código de fornecedor.

O circuito carregou PB27 com 1 kΩ para terra, medindo aproximadamente
3,155 V no nível alto e zero no baixo. Uma fonte externa em PB26 produziu
uma IRQ12, com IPSR28. O status lido foi `0x0c000000`: além da entrada,
o PIO registrou a borda anterior da saída PB27, mesmo mascarada para IRQ.
Esse foi um ajuste do oráculo inicial, não uma correção do periférico.

O `SysTick_Config` do CMSIS configurou o timer nativo em 1 ms; após três
interrupções, com IPSR15, a aplicação desligou SysTick e apagou PB27.
Os mapas foram retirados no fim de todas as épocas.

## Matriz e controle negativo

Passaram 48 cenários normais, totalizando 96 execuções de firmware:
seis fatores (1/1,5/2/2,5/3/Livre), duas origens, exclusivo/serviço e
idle desligado/ligado. O serviço repetiu três épocas; o caminho exclusivo
executou uma. Os traces e os estados finais coincidiram por modo em toda
a grade de fatores, origens e idle, preservando a fase fracionária entre
épocas do serviço.

Passaram também quatro controles negativos, com oito épocas. Neles,
somente o vetor de reset da imagem carregada foi direcionado a `main`,
mantendo a RAM corrompida. A aplicação detectou a ausência de inicialização
e sinalizou erro 1 antes de configurar o clock. Assim, o ensaio distingue
o reset real de uma entrada direta que deixasse o loader preparar tudo.
O fonte e o ELF de referência do SDK não foram editados por esse controle.

Total: 52 processos, 104 épocas; os dois probes anteriores estão
classificados como diagnóstico. Nenhum modelo de produção precisou ser
alterado nesta etapa: os controladores aceitos anteriormente atenderam
ao protocolo do startup publicado.

## Evidências e reprodução

[Manifesto](execucao/r08-sam3x-sdk-startup/manifesto.json) e
[pacote textual com 757 entradas](execucao/r08-sam3x-sdk-startup/evidencia-texto.zip).
O pacote contém fontes próprias, relatórios, comandos, logs e origens/hashes
do SDK. Não contém os corpos do SDK, binários, ROMs, áudio ou logs privados
do computador. O arquivo `system_sam3xa.c` conserva o marcador literal
`$asf_license$`; esta etapa não o relabela nem resolve a revisão de
distribuição/licenças do gate R02.

Use um clone do ArduinoCore-sam no commit fixado e uma composição nativa
integral verificada. O runner é `test_sam3x_sdk_startup.py`, com `--native
<build/report.json> --core <referência/report.json> --sdk <clone> --output
<nova>`. `--smoke` executa um circuito; a campanha completa pode usar
`--reuse-binaries <smoke/report.json>`, verificando os hashes e mantendo o
build aceito intacto. `publish_sam3x_sdk_startup.py` verifica a grade,
controles, traces e identidades antes de publicar.

## Gates que continuam abertos

Continuam pendentes Arduino `main/init`, variante, bibliotecas e corpus
de sketches reais, criação/paleta/UI de placa e depuração completa.
Boot ROM/GPNVM, espelhos SRAM, demais IPs SAM/PDC, filtros/AF e sincronização
física de entrada também permanecem abertos. Os clocks/tempos do modelo
são nominais; wait states não acrescentam latência física de execução e
os contadores não são certificação de ciclos de silício.

Permanecem ainda clocks independentes entre MCUs do serviço, restart,
unload e rollback completos, pacote reconstruível/licenças, soak/RSS,
desempenho sustentado/IRQ100k e os demais alvos da auditoria. Não houve
medição nova de throughput nesta etapa. A meta integral continua ativa.
