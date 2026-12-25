# STM32F411CE experimental no editor — R03/R09 parcial

Atualização posterior: [HAL e instrumentos após reinícios](F411_HAL_EDITOR_R03.md)
amplia esta rota com o ELF HAL identificado e prefixos analógicos/digitais.
As pendências e resultados abaixo conservam o escopo deste primeiro marco.

O editor agora permite inserir o perfil `stm32f411ce`, escolher firmware,
salvar o projeto e reconstruir o circuito pelo Core principal real. A
entrada aparece na paleta digital experimental e no comando
`lasecsimul.insertCheckedStm32F411`. A configuração de máquina
`lasecsimul.lqemu.stm32f411ProviderPath` aponta para a DLL ARM checked;
esse caminho não é gravado no projeto portátil.

## Contrato delimitado

O perfil exige `stm32f411ce-hal-dma-profile`, formato 3, Cortex-M4F,
ARMv7E-M, reset de 16 MHz, 86 IRQs externas e quatro bits de prioridade.
Confere flash de 512 KiB, alias de boot e SRAM de 128 KiB. Expõe 36 GPIOs
lógicos do encapsulamento CE/UFQFPN48: PA0–15, PB0–15 exceto PB11,
PC13–15 e PH0–1. Não é o desenho físico de uma revisão Black Pill e
não inclui pinos de alimentação ou NRST no símbolo.

Inspecionar/inserir não inicia a CPU. O firmware ARM usa o serviço com
clock já existente; a extensão recusa combinações com mais de um ARM
checked nessa rota antes de carregar parcialmente o grupo. Não há
promessa de múltiplos domínios de clock independentes.

O adaptador STM32 DMA passa a conservar o descritor usado na criação e
a exigir bytes idênticos no carregamento. Essa verificação acontece
antes da abertura do backend. O controle negativo muda somente o nome
num descritor estruturalmente válido; depois da recusa, o carregamento
correto continua possível na mesma execução. A proteção vale para os
adaptadores DMA existentes; os demais adaptadores STM32 não foram
convertidos por esta mudança.

O perfil tem USART por fios, mas seu adaptador não oferece a drenagem de
bytes necessária ao monitor serial do editor. A inspeção não anuncia
essa capacidade. Esta etapa não implementa USB, programação de flash,
ROM de boot ou suporte completo aos periféricos/placa.

## Validação executada

O build incremental compilou a factory e o adaptador STM32, reutilizando
85 objetos do executável principal e o arquivo estático já vinculado
por hash. O mapa de link exige as duas novas unidades e recusa seleção
das versões antigas desses membros no arquivo estático. Fontes
históricos divergentes são ligados somente aos snapshots exatos dos
relatórios anteriores; não existe dispensa genérica de identidade.
Não é um build limpo do Core.

A DLL ARM usada é a reconstrução completa de 722 unidades do
[pacote próprio v2](PACOTE_REPLAY_PROPRIO_R02.md), SHA-256
`07754d767720afd56cf81ddcfe74a6548dcb53fa56da8d7720051462ceb71fc7`.
Não foi novamente compilada nem substituiu o runtime instalado.

Passaram as compilações TypeScript de testes, extensão e webview, e
cinco suítes: CoreClient, inserção, projeto, firmware e serializer.
O teste real do editor usa a superfície VS Code simulada, os módulos
reais da extensão, IPC e o executável principal real. Passaram sete
processos: fatores pedidos 1; 1,5; 2; 2,5; 3; Livre (`0`); e troca 1→3.
Cada processo percorreu duas execuções, com identidade nova, geração
crescente, tempo inicial zero e quatro transições de GPIO: **14 épocas
e 56 transições**. O firmware assembly próprio lê PA0 e escreve PC13;
não é um ensaio HAL, DMA ou de throughput.

Também foram conferidos projeto movido para diretório com espaços,
nomes Unicode, referências relativas, DLL ausente do arquivo portátil,
recusa de F401 e de SRAM divergente, cache de firmware por execução,
recusa de alteração do ELF durante a execução, pausa e shutdown limpo.

O navegador Edge executou os bundles reais do esquema e da paleta:
36 terminais e rótulos sem sobreposição, título STM32F411CE, indicação
3,3 V/experimental, menu de firmware, ícones e encaminhamento da ação.
A moldura VS Code e o tema são simulados; isso não equivale a ensaio
manual dentro de uma instalação completa do VS Code. Imagens ficaram
privadas; o pacote publicado contém apenas textos.

Regressões no mesmo Core novo: SAM3X passou duas épocas; ATmega328P e
ATmega32U4 passaram quatro épocas no total com o provider AVR atual
validado na campanha ADC32U4. A primeira tentativa usou um provider AVR
histórico e o Leonardo retornou `startup failed: -28`; o mesmo input
falhou da mesma forma no Core principal anterior. Essa tentativa e a
comparação de baseline permanecem registradas. Não se declara
compatibilidade do perfil atual com qualquer DLL AVR histórica.

## Evidência e pendências

[Manifesto e pacote textual](execucao/r03-f411-editor/manifesto.json):
60 entradas; SHA-256 do ZIP
`3a992383428b530f798fcaae4f58d4cd2b9c3cde0f864ac968f6dd2c9c5eee26`.
Preservam comandos, hashes, fontes próprios, estados e logs funcionais.
Binários, corpos de SDK/terceiros, saídas brutas de compilador, imagens
e logs/sensores privados do PC não foram publicados. As tentativas com
path incorreto do serializer e a preparação inicial de descritor que
violava a raiz de herança ficaram privadas; o primeiro erro do runner
e sua correção estão no pacote. Não foram falhas do produto.

Entry points: `checkedF411Editor.realCore.test.ts`,
`build_f411_editor_core.py`, `checked-sam3x-browser.cjs` e
`publish_f411_editor.py`. Cada campanha/saída de build deve ser nova.
O teste usa as variáveis `LQEMU_F411_EDITOR_CORE`, `PROVIDER`,
`DESCRIPTOR`, `FIRMWARE`, `BAD_DESCRIPTOR`, `MISMATCH_DESCRIPTOR` e
`BAD_MEMORY_DESCRIPTOR`, todas com o prefixo `LQEMU_F411_EDITOR_`;
`RATE` escolhe o fator ou `switch`, e `STATE_OUT` registra o estado.
Os inputs externos continuam identificados pelos relatórios: esta
montagem ainda depende dos artefatos históricos e não encerra R02.

Faltam ampliar esta rota do editor com HAL a 100 MHz, clock/SysTick e
histórias de instrumentos em reinícios; executar o corpus completo
contra a composição final; validar fidelidade/hardware e periféricos
restantes. Não houve nova medição de velocidade ou memória. Pedir 3×
não prova alcançá-lo; IRQ100k em tempo real, origem histórica de 1,71×,
velocidade global de FPGA/CLP/gráficos/áudio, soak integrado, plataformas,
unload/restart terminal e fonte/build/CI/notices/licenças independentes
continuam abertos. A meta integral da auditoria permanece ativa.
