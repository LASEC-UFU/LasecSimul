# R08: corpus Arduino ADC, IRQ37 nativa e fluxo de editor

Esta campanha amplia a [fatia anterior de ADC](SAM3X_ADC_ARDUINO_R08.md).
O sketch próprio usa os 56 fontes originais do Arduino SAM, com `USBCON`,
e verifica suas leituras antes de sinalizar sucesso pelo circuito. Passaram
92 cenários de processo e 182 épocas, com 73 comandos reaproveitados por
hash e revalidados. A auditoria completa permanece aberta.

| Grupo | Cenários | Épocas | Aceite |
|---|---:|---:|---|
| Corpus nativo | 48 | 96 | 6 fatores, 2 origens, exclusivo/serviço, idle real 0/1, traces iguais por origem/modo/época |
| Editor/fábrica ADC | 14 | 28 | 6 fatores e troca 1→3→livre, idle real 0/1, projeto movido, cache e Stop/Start |
| Correção idle do sketch anterior | 24 | 48 | HORIZON=0 e traces iguais aos resultados anteriores |
| Tensão incorreta | 2 | 4 | Erro do convidado e testemunha elétrica, exclusivo/serviço |
| SAM anterior, Uno e Leonardo pelo editor | 3 | 6 | Host atual, ramo anterior preservado |
| Contrato local ADC | 1 | 0 | Estado/clock/pinos/IRQ do adaptador |

## Firmware e sinais observados

O firmware `sam3x_arduino_adc_corpus.cpp` executa:

- `analogReadResolution(10)` e `(12)` com `analogRead()` nas doze entradas
  A0–A11, usando os metadados da variante original;
- `adc_init`, configuração de timing/trigger, habilitação de canal/IRQ e
  `adc_start` originais, com handler ADC próprio e instrução WFI do Cortex-M3;
- uma conversão em AD7 por IRQ37, exigindo exatamente uma chamada, IPSR53,
  resultado 2048, ACK por LCDR/IDR e ausência de pending no final;
- sequência numérica nos 15 canais externos, com polling do último EOC,
  TAG, GOVRE, OVER, leitura de cada CDR e efeitos de limpeza de status;
- sequência programada nos slots 0/7/14, lendo os canais 7/14/0, com os três
  pinos correspondentes atribuídos ao ADC;
- construtor, `.data`, `.bss`, interrupção elétrica de GPIO, millis/micros,
  `delay(3)`, finalização e testemunha de erro.

Há quinze fontes elétricas reais no Core, ligadas a PA2/3/4/6/22/23/24/16 e
PB12/13/17/18/19/20/21. O padrão repete cinco níveis: 0, 0,825, 1,65, 2,475
e 3,3 V; os códigos de referência de 12 bits são 0/1024/2048/3072/4095.
Os valores de 10 bits seguem a redução original do Arduino. É um corpus
finito com esses níveis, não uma calibração física completa de cada entrada.

O handler ADC vem da aplicação própria; o SDK e o vetor de startup não são
substituídos por stubs. O ELF deve ter ADC_Handler diferente do handler de
falha. O próprio convidado testa os resultados e só apaga o LED D13/PB27
depois de todos os checks. D23/PA14 alto indica erro; o LED permanece alto.
Um timeout virtual de cinco millis impede uma espera infinita por IRQ ADC.

A sonda C++ também lê a RAM real do firmware e confere os resultados,
envenenando o armazenamento antes de cada binding e retendo suas alocações
durante inspeções. A IRQ37 passa pelo modelo, publicação Core, NVIC e
execução TCG do handler, em vez de ser chamada diretamente pelo teste.
O controle de tensão incorreta alimenta AD7 com 0,825 V em lugar de 1,65 V:
o convidado deve registrar erro 20, retornar 256 no primeiro analogRead e
sinalizar erro no circuito, sem produzir o sinal de sucesso.

O primeiro controle negativo registrou corretamente erro 20 e valor 256,
mas a sonda falhou ao medir D23 sem conexão externa observável. O teste
foi corrigido ligando uma carga de 1 MOhm ao terra; não se mudou o modelo
nem o firmware. O sinal alto então passou nos dois modos. No C++ essa carga
é adicionada somente no ramo negativo, deixando o circuito e as verificações
nativas positivas anteriores intactos. O editor também usa uma carga de
1 MOhm, para que sua testemunha de erro seja uma tensão efetivamente resolvida.

Referência primária: [SAM3X/SAM3A Rev. C, capítulos 43 e 45](https://ww1.microchip.com/downloads/en/devicedoc/atmel-11057-32-bit-cortex-m3-microcontroller-sam3x-sam3a_datasheet.pdf).
Tempos e conversão permanecem nominais; não se certificam ruído, impedância,
jitter, comportamento completo de silício ou todos os modos ADC/PDC.

## Fábrica, editor e projeto

O teste TypeScript usa a inserção `mcu.checked`, inspeção de descritor,
seleção de firmware, serialização com caminhos relativos, mudança de pasta,
reconstrução do Core, configuração de fator, Start, carga de grupo, resume,
pause e Stop reais. O host executa `CoreApplication` e a fábrica ordinária;
o provider ARM, os modelos e o circuito são reais. As fontes e conexões de
ensaio são criadas pelo IPC após recarregar o projeto do MCU; não se afirma
que essa configuração de quinze fontes foi salva pelo teste de portabilidade.

A superfície/configuração VS Code e os diálogos são simulados. O convidado
decide se os ADCs/IRQ/sequências passaram; a extensão verifica o LED e a
testemunha de erro por `getNodeVoltages`. Isso fecha a passagem funcional
do descritor ADC pela fábrica/editor, sem introduzir uma API especial de
leitura de RAM no produto ou simular o resultado no cliente TypeScript.

Dois Start/Stop completos exigem execução nova e geração crescente. A carga
repetida na mesma execução usa o cache; alterações nos bytes do ELF ou do
descritor durante a pausa são recusadas, sem avançar o tempo ou recarregar
parcialmente o grupo. O caminho da DLL continua sendo configuração do
ambiente, não um dado portátil do projeto.

O ramo anterior SAM e os fluxos Uno/Leonardo também são executados no host
atual. O renderer/paleta não mudou: as evidências anteriores de navegador
permanecem verificadas por hash, sem novo aceite visual de placa ou novo
render de navegador nesta campanha.

## Correção da evidência de idle anterior

O coletor `test_sam3x_adc.py` no commit `44a9d0f1d` configurava
`LASECSIMUL_LQEMU_IDLE_FAST_FORWARD`. Esse nome não é lido pelo driver.
`CheckedCpuScheduler.cpp` consulta `LASECSIMUL_LQEMU_IDLE_HORIZON`; portanto,
os dois rótulos idle 0/1 daquele grupo Arduino usaram o comportamento padrão.
As conclusões de boot, valores ADC, fatores, origens e bindings permanecem;
aquela execução, sozinha, **não provou** a alternância de idle.

O coletor foi corrigido, e esta campanha repete os 24 casos rotulados idle=0
do sketch anterior com `IDLE_HORIZON=0` de verdade. Compara seus traces
MMIO/estado aos logs anteriores preservados. A matriz nova do corpus usa a
variável correta nos dois estados, tanto no processo nativo quanto no editor.
O publisher confere os ambientes registrados, além dos resultados. O arquivo
de evidência anterior é histórico e permanece intacto; esta correção é
registrada por cima, sem reescrever seus logs ou apresentá-los como novos.

Os coletores anteriores de USB, SDK e editor já usavam HORIZON e não são
desqualificados por esse erro específico. Não se alterou o Scheduler nem
se habilitou um atalho no produto para fazer o teste passar.

## Reprodução e preservação

```powershell
python engine/integration/qemu-static/build_sam3x_arduino.py --sdk <clone-fixado> --sketch engine/tests/fixtures/sam3x_arduino_adc_corpus.cpp --output <firmware-novo>
python engine/integration/qemu-static/test_sam3x_adc_corpus.py --adc <adc-anterior/report.json> --firmware <firmware-novo/report.json> --editor <editor-anterior/report.json> --output <smoke-novo> --smoke
python engine/integration/qemu-static/test_sam3x_adc_corpus.py --adc <adc-anterior/report.json> --firmware <firmware-novo/report.json> --editor <editor-anterior/report.json> --output <full-novo> --reuse-binaries <smoke-novo/report.json>
python engine/integration/qemu-static/publish_sam3x_adc_corpus.py --report <full-novo/report.json> --smoke <smoke-novo/report.json> --adc <adc-anterior/report.json> --firmware <firmware-novo/report.json> --editor <editor-anterior/report.json> --output <pacote-novo>
```

As referências aceitas não são recompiladas no lugar. O Core anterior é
copiado para uma pasta privada, o cache é preservado com UUID e a cópia é
configurada usando o mesmo caminho exato do compilador. São no máximo dois
jobs de compilação e um processo nativo de cada vez. O build inicial conserva
por hash 79/80 objetos comuns; a DLL ARM e os modelos de IP não mudam.

A primeira fase já tinha fechado a matriz nativa e a correção de idle
quando a sonda negativa sem carga falhou. Seus fontes, comandos e logs
foram preservados. O publisher exige que a diferença do teste C++ seja
exatamente a adição da carga dentro de `if(wrong)`. A nova compilação repete
três bindings positivos; seus traces também coincidem com os da primeira
fase. Assim são reutilizados 47 casos nativos e 24 reparos de idle daquela
fase, além de dois comandos do smoke atual: 73 comandos ao todo. Os dois
controles negativos, os 14 casos de editor ADC e os três controles anteriores
são executados com os testes corrigidos, sem reaproveitar o editor antigo
sem carga. O próprio `lqemu_checked_host.lib` é byte idêntico à referência.

O publisher compara os hashes relativos de todo o SDK exportado com o build
anterior. O pacote contém fontes próprios, relatórios, logs e estados de
projeto, sem corpos do SDK, executáveis, DLLs, ELFs, imagens ou logs privados
do PC. Um fonte TypeScript preexistente com NUL literal é representado por
JSON escapado com hash e reconstrução exata; o arquivo do produto não muda.

Evidências: [manifesto](execucao/r08-sam3x-adc-corpus-editor/manifesto.json) e
[pacote textual](execucao/r08-sam3x-adc-corpus-editor/evidencia-texto.zip), com
1.338 entradas textuais, fontes das duas fases e diagnóstico da sonda inicial.

Continuam abertos corpus Arduino/bibliotecas completos, UART/SPI/TWI/DAC/
timers/PDC/DMA e demais IPs, modos completos ADC/USB, placa Due física/GDB,
fidelidade da configuração IRQ PIO já registrada, clocks independentes,
restart/unload/rollback nativos globais, distribuição/licenças, rebuild limpo,
soak/RSS, desempenho sustentado/IRQ100k, integração global FPGA/CLP/áudio/
gráficos e as demais plataformas da auditoria. Os fatores continuam sendo
semântica de tempo virtual; a seleção não garante throughput sustentado do PC.
A meta integral permanece ativa.
