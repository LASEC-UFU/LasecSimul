# R08: SAM3X experimental no editor e em projetos portáveis

Marco posterior: a [compilação Arduino original com USB](SAM3X_ARDUINO_FRONTEIRA_R08.md)
identifica a primeira dependência de boot ainda recusada pelo perfil.
O fluxo experimental abaixo continua usando o ELF de startup SDK já aceito.

O perfil SAM3X já ligado à [fábrica/IPC do Core](SAM3X_IPC_R08.md) passa a
ter comando de inserção e item na paleta, sob Microcontroladores → Experimental.
O projeto pode conservar o descritor, os 103 pinos e o firmware, ser movido
para outra pasta e reconstruir o componente no Core. A execução usa o
serviço checked de um MCU, com carga explícita antes de retomar a simulação.

Isso entrega o fluxo do componente experimental, sem declarar uma placa
Arduino Due completa. O corpo identifica SAM3X8E, PIO 3,3 V e Experimental;
não oferece nomes D0/D13 que exigiriam o mapa de placa ainda pendente.

## Uso e comportamento

O comando **Inserir SAM3X8E experimental (PIO 3,3 V)**, também disponível na
paleta digital, pede um descritor `.lqchip`. A inspeção fria exige o perfil
`sam3x-pio-clock`, Cortex-M3 e os 103 nomes válidos. A inserção só ocorre
no circuito raiz, com simulação parada. Cancelamento, projeto trocado,
falha do Core e rollback usam o mesmo fluxo anterior do AVR.

Os rótulos têm espaço vertical de aproximadamente 24 pixels entre pinos
do mesmo lado. O corpo de 160×1.296 é um símbolo lógico de laboratório,
não o encapsulamento físico nem a placa Due. A dica visual de perfil é
derivada dos metadados validados ao inserir e reabrir; não seleciona o
hardware e não muda a tensão do modelo no Core.

O menu **Carregar firmware** pede ELF/BIN e, se necessário, a DLL ARM local.
O caminho fica em `lasecsimul.lqemu.sam3xProviderPath`, com escopo de máquina;
AVR conserva sua configuração separada. O projeto não fornece um caminho
de biblioteca para carregamento automático. Abrir, mover ou reconstruir
o circuito não inicia a CPU.

O carregamento SAM usa explicitamente `lqemu-service`; AVR mantém seu caminho
anterior. A chave de cache inclui perfil, conteúdo SHA256 dos três arquivos
e identidade de execução. Retomar a mesma execução não recarrega o firmware;
uma nova execução exige novo binding. Mudanças no firmware, descritor ou
provider durante a execução pedem Stop antes de recarregar.

Dois SAM3X no mesmo circuito são recusados antes da primeira carga, pois
o clock dinâmico atual só foi aceito no serviço de um MCU. Isso não encerra
o gate de clocks independentes. Depuração GDB checked continua recusada
explicitamente, sem fallback para outro backend.

## Projeto e validação

O esquema conserva `checkedMcu.profile`, `chipDescriptor` e `pins`; o perfil
novo não exige mudar a versão 2 do projeto. Caminhos são relativos no disco
e absolutos no editor. A validação admite PA0–29, PB0–31, PC1–30 e PD0–10;
PC0/ERASE, números fora da faixa, zeros iniciais, duplicatas, coordenadas
não finitas e campos de biblioteca são recusados. O adaptador do Core
continua sendo a autoridade sobre o descritor selecionado.

A campanha usa os comandos reais da extensão e um `CoreApplication` real
através de named pipe. A superfície VS Code de diálogos/configuração é
simulada; o Core, o provedor ARM, o solver e o firmware não são mocks.
O ELF é exatamente o do [startup SAM/CMSIS fixado](SAM3X_SDK_STARTUP_R08.md),
sem recompilar o SDK ou substituir os handlers originais de reset/clock.
A aplicação e seus handlers PIO/SysTick continuam próprios.

Cada processo SAM insere o componente, escolhe firmware, salva, copia o
projeto/descritor/ELF para outra pasta, reabre e reconstrói o Core. Depois
faz duas execuções completas Start/Stop, com origem virtual zero, binding
novo, geração crescente, cache por execução, fonte externa em PB26 e
saída PB27 carregada por 1 kΩ. O alto deve ser aproximadamente 3,154875 V;
após a IRQ elétrica e os SysTicks do SDK, a saída deve ficar baixa.
Alterar o ELF na pausa é recusado sem carregar ou avançar o tempo.

A grade SAM cobre sete cenários de ritmo (1/1,5/2/2,5/3/Livre e troca
1→3→Livre), com idle desligado/ligado: 14 processos, 28 execuções. A regressão
repete o fluxo anterior de Uno e Leonardo nos sete cenários, outros
14 processos e 28 execuções. Esses ensaios usam ELF; o seletor também aceita
BIN pelo loader existente, mas o boot deste SDK em BIN não foi ensaiado aqui.

Os bundles reais de esquemático e paleta são carregados em navegador
headless para SAM3X, ATmega328P e ATmega32U4. Verificam 103/23/26 terminais,
rótulos sem sobreposição, identificação do perfil, ausência de placeholder,
menu de firmware e encaminhamento do comando permitido; ação desconhecida
é rejeitada. A primeira sonda encontrou o comando SAM ausente da lista
permitida do host e levou à sua correção. O teste não equivale a uma sessão
manual completa do Extension Host do VS Code.

Cinco suítes unitárias cobrem CoreClient, inserção, conversores do editor,
serialização e firmware/cache/recusas. A serialização inclui os quatro
projetos de referência. As compilações TypeScript do projeto e dos módulos
ESM da webview são sequenciais. Não houve compilação C/C++ nesta etapa:
o host Core, os objetos e os providers anteriores foram preservados por hash.

## Evidências e limites

O runner `test_sam3x_editor.py` recebe `--core <ipc/report.json> --sdk
<sdk/report.json> --baseline <pio/report.json> --output <pasta-nova>`.
`--smoke` reduz a grade e não serve como aceite completo. O publisher
`publish_sam3x_editor.py` verifica hashes, grades, logs e relatórios de
navegador antes de produzir o [manifesto](execucao/r08-sam3x-editor/manifesto.json)
e o [pacote textual](execucao/r08-sam3x-editor/evidencia-texto.zip).
Imagens de diagnóstico permanecem externas, com hashes; SDK, binários,
ROMs, áudio e logs privados do computador ficam fora. Fontes que contêm
NUL literal são preservados como strings JSON escapadas, sem mudar o produto.

Os testes verificam funcionalidade e ordem, sem prometer taxa sustentada,
comparar desempenho de IRQ100k ou certificar ciclos físicos. Os instantes
observados por IPC assíncrono não substituem o oráculo temporal agendado
da campanha anterior. A taxa configurada continua sendo a solicitada.

Continuam pendentes mapa/pacote físico e demais funções de placa, Arduino
main/init/variante/bibliotecas e corpus de sketches, boot ROM/GPNVM, demais
IPs, GDB, clocks independentes, reinício/unload/rollback nativos completos,
licenças/distribuição, soak/RSS, desempenho sustentado e os demais alvos.
A meta integral da auditoria permanece ativa.
