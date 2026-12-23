# Inserção visual do laboratório AVR — R07 parcial

O comando **LasecSimul: Inserir AVR experimental (GPIO 5 V)** e a ação da paleta **Digital → Microcontroladores → Experimental** selecionam um descritor `.lqchip` e inserem o perfil no circuito raiz parado. O modelo e os pinos vêm da consulta fria `inspectCheckedMcu` do Core, usando a mesma validação/adaptador da criação real. A consulta não abre provider, não cria CPU e não depende de mapa AVR duplicado na interface.

Os descritores finitos podem ser gerados pelos comandos abaixo; ainda não constituem um pacote instalado para o usuário:

```powershell
python engine/tools/compile_chip.py engine/chips/atmega328p-16mhz-cpu.xml --format 3 --output atmega328p.lqchip
python engine/tools/compile_chip.py engine/chips/atmega32u4-16mhz-cpu.xml --format 3 --output atmega32u4.lqchip
```

Depois da inserção, **Carregar firmware** seleciona ELF/BIN e o provider local quando necessário; o [fluxo de Run](AVR_FIRMWARE_EDITOR_R07.md) inicia pausado e carrega a CPU no tempo zero. Salvar/reabrir conserva perfil, pinos e referências relativas. A abertura/inspeção/inserção, isoladamente, não executa o firmware.

## Consistência do editor

O assistente aguarda a conexão do Core antes de capturar o contexto do projeto: o carregamento inicial de catálogo não é confundido com uma troca posterior de documento. Cancelar, estar em execução ou editar subcircuito não cria componente. Antes da inserção enfileirada, verifica novamente projeto/estado/conexão; se o contexto muda depois da criação nativa, remove a instância antes de publicar a alteração no editor. Falha de inspeção/criação não deixa componente apenas na tela.

O símbolo tem corpo próprio de laboratório, indicação **AVR / GPIO 5 V / Experimental**, 23 ou 26 terminais e nomes lógicos legíveis. A geometria enviada ao Core usa a mesma função do desenho. O painel checked não oferece Binário QEMU nem o menu GDB, capacidades ausentes nesse perfil. Não se representam encapsulamento, pinos de alimentação, aliases Arduino ou fuses.

## Evidência executada

- **Core:** inspeção válida/recusas, ausência de DLL antes da carga, identidade/tempo e regressões em 60 inicializações AVR pelo circuito, 32 pelo IPC e 12 cenários F411. [Manifesto](execucao/r07-avr-insert-core/manifesto.json).
- **Extensão:** compilação host/Webview/laboratório; assistente com cancelamento, indisponibilidade, execução ativa, mudança de contexto, resposta com pinos duplicados, recusa e retirada após mudança; inicialização de conexão que atualiza o catálogo; seleção, geometria, ausência de carga automática e regressões de firmware/projeto/CoreClient/esquemático/velocidade. [Manifesto](execucao/r07-avr-insert-client/manifesto.json).
- **Executável oficial:** o alvo CMake `lasecsimul-core` Release/MSVC foi construído em diretório isolado, incluindo o main de produção, em 86 tarefas. O executável instalado/protegido anterior foi preservado. O grafo de build e bibliotecas existentes foram reutilizados; não é prova de checkout limpo ou distribuição reconstruível. [Build e identidade](execucao/r07-avr-insert-production/manifesto.json).
- **Assistente/firmware com Core oficial:** 16 cenários/32 inicializações, dois modelos, fatores 1/1,5/2/2,5/3/Livre/troca, mais dois casos com provider GCC. O assistente chama a inspeção real, cria a instância, salva/reabre, conecta PB0 a 5 V e PB5 a 1 kohm/terra. Exige início em zero, cache sem recarga, GPIO em aproximadamente 4,807692 V, mudança de firmware recusada na pausa sem avançar tempo, Stop/Start com identidade nova e shutdown limpo. [Manifesto](execucao/r07-avr-insert-native/manifesto.json) declara `productionMain: true`.
- **Interface renderizada:** HTML/CSS e módulos ESM reais do esquemático e da paleta em Chromium/Edge headless. Estados foram produzidos pelo ensaio nativo do assistente. Exige 23/26 terminais e rótulos corretos sem sobreposição, corpo AVR próprio, ausência de placeholder desconhecido e de Binário QEMU/GDB, mensagem Carregar firmware e encaminhamento da ação da paleta; ação desconhecida é ignorada. [Manifesto e capturas](execucao/r07-avr-insert-browser/manifesto.json).

A inspeção das primeiras capturas encontrou o fallback gráfico de resistor e o campo QEMU herdado. Ambos foram corrigidos e as capturas/testes foram repetidos. Os testes substituem a superfície VS Code e seus diálogos; não houve sessão interativa numa janela VS Code. Tema representativo é injetado na paleta como o VS Code faz com suas variáveis CSS. CPU, solver, DLLs, IPC e executável oficial são reais no ensaio nativo. As capturas são da interface real renderizada, não desenhos substitutos.

Reprodução: `test_avr_gpio_core.py --ipc` prepara o host/fixtures nativos; `test_avr_editor_client.py --output <nova-pasta>` recompila a extensão e verifica o assistente; `test_avr_editor_core.py` aceita `--production-manifest <manifesto-build>` para usar o executável oficial com os mesmos fontes. O teste `extension/test/e2e/checked-avr-browser.cjs <pasta-matriz-nativa> <manifesto-client> <nova-pasta>` verifica o renderer e a paleta. Os manifests registram comandos, entradas, artefatos e limites. Não se publicam executáveis/DLLs/ELF ou código de terceiros.

## Fronteiras ainda abertas

A inserção visual é do perfil experimental GPIO no circuito raiz. Faltam aceitação completa de edição/composição com subcircuitos/Dashboard, instalação dos descritores/provider, placas Uno/Leonardo, ISA/periféricos/corpus Arduino e comparação independente do backend. Os ensaios por fator não medem throughput sustentado. Xtensa/LX6/LX7, Due, demais gates F411, IRQ100k, velocidades globais/áudio/consumidores, soak, precisão/bancada e distribuição/licenças continuam no objetivo integral.
