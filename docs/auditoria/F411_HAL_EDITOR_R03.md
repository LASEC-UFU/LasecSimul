# HAL e instrumentos após reinícios no editor — R03/R09 parcial

Esta etapa amplia a [integração F411 no editor](F411_EDITOR_R03.md).
O mesmo componente atravessa HAL → GPIO → HAL → GPIO, cada vez com
Start pausado, carregamento pelo comando da extensão, Executar/Pausar
e Stop. São execuções lógicas no serviço residente; não são quatro
processos nativos nem quatro power cycles físicos.

## Caminho e oráculo

Foi reutilizado o executável principal incremental da etapa anterior,
com sua factory e adaptador DMA novos. A DLL ARM é a reconstrução
de 722 unidades do [perfil próprio v2](PACOTE_REPLAY_PROPRIO_R02.md),
SHA-256 `07754d767720afd56cf81ddcfe74a6548dcb53fa56da8d7720051462ceb71fc7`.
Não houve compilação C++, troca de DLL instalada ou alteração de firmware
aceito. Inputs e objetos do Core são novamente conferidos por hash.

O ELF HAL preservado é
`6e376fdcb01d88574be09460d694113f137123d60902df3cb4b52a4c911fe4e1`,
já vinculado à campanha funcional da DLL. Ele usa HAL/CMSIS reais,
configura HSE de 25 MHz e PLL para 100 MHz, FLASH com três wait states,
VOS scale 1 e SysTick de 1 kHz. Executa quatro mudanças de PC13 com
`HAL_Delay(2)`, `HAL_Delay(2)` e `HAL_Delay(1)`, depois WFI.
O outro ELF é o assembly próprio que espelha PA0 em PC13 em HSI.

Nesta rota IPC não se lê diretamente a RAM de resultados nem o
registrador de clock. A evidência nova é a execução desse ELF identificado,
as quatro bordas e os intervalos observados nos instrumentos. Os
valores de clock/RAM diretamente inspecionados nas campanhas nativas
anteriores não são apresentados como uma nova leitura IPC.

## Resultados

Passaram sete processos nos fatores pedidos Livre (`0`), 1; 1,5; 2;
2,5; 3; e troca de 1 para 3. São **28 épocas**, 14 HAL e 14 GPIO.
Cada troca carrega o firmware pela função real da extensão, com cache
por execução, identidade distinta e geração crescente. Os controles
anteriores de descritor, mapa de memória e alteração de ELF continuam
ativos. A moldura VS Code é simulada; IPC e executável são reais.

O circuito acrescenta analisador lógico de oito canais e osciloscópio
de quatro canais. PC13 alimenta d0/ch1 e o resistor de 1 kΩ; os outros
canais ficam no terra. Captura a cada 20 µs, com assinatura de retenção
sem ACK durante a leitura, para que Livre não sobrescreva o começo.
Após pelo menos 12,02 ms virtuais, pausa e lê exatamente o prefixo de
601 linhas, de zero a 12 ms. A duração final da execução pode ultrapassar
esse prefixo; não se afirma igualdade de todas as linhas posteriores.

As 14 capturas HAL produziram o mesmo SHA-256 completo do prefixo
digital `625bcde5804e805ec303a589aac5d2ee8a04a0050e50bd7a9feff73be70209ef`
e do prefixo analógico
`c39424c366887b34a22926ff5c38582af041755dca5d87c839fbdece44c36f62`.
São **8.414 linhas digitais e 8.414 linhas por canal analógico**.
Os timestamps foram comparados linha a linha, sem perda/sobrescrita
indicada; os canais aterrados permaneceram em zero. Cada amostra de
ch1 coincide com o nível digital e com a saída nominal carregada,
`3,3 × 1000/1040 V`, tolerância de 10 µV.

As bordas digitais amostradas foram alta em 40 µs, baixa em 3,04 ms,
alta em 6,04 ms e baixa em 8,04 ms. A resolução desse oráculo é 20 µs;
não se declara precisão de borda de silício. A sequência de atrasos é
coerente com o tick adicional de `HAL_Delay`. Os mesmos bytes reaparecem
após executar o firmware GPIO entre as duas épocas HAL. Stop conserva
os prefixos e fecha a cauda digital sem acrescentar sequência.

O controle negativo fornece o ELF GPIO no lugar do HAL, mantendo Core,
DLL, descritor e teste. Ele chega à janela de instrumentos e é recusado
pela ausência da sequência de quatro bordas; não grava um histórico
de sucesso. Não depende de falha ao abrir um arquivo ou carregar a DLL.

## Tentativas preservadas e reprodução

A primeira tentativa usou `step` com a execução pausada. O Scheduler
respeitou a pausa e permaneceu em zero; esse ensaio não foi aceito como
execução HAL. O caminho final usa Executar/Pausar e retenção, igual à
rota disponível no editor. Este marco não implementa um comando de
single-step que ignore a pausa.

Ao acrescentar o osciloscópio, a compilação TypeScript apontou inferência
do tipo de `series` e dos argumentos de seu callback. O compilador antigo
emitiu JS apesar do erro, permitindo uma rodada diagnóstica, que não é
a rodada final aceita. Foi acrescentada a anotação de tipo e feita uma
compilação nova com `noEmitOnError: true`; comando, fontes e saídas estão
vinculados por hash. Depois disso a matriz completa e o negativo foram
novamente executados. Um preflight do runner também recusou a comparação
de path curto/longo do Windows; passou a normalizar ambos com `resolve()`.
Saídas anteriores ficaram preservadas.

`test_f411_editor_hal.py --editor CAMPANHA_EDITOR --native CAMPANHA_DLL
--tests JS_COMPILADO --compilation RECIBO_TSC --output SAIDA_NOVA` verifica
o Core, DLL, ELF, compilação e dependências selecionadas, executa a matriz
e o negativo, e grava `report.json`. A compilação pode usar o
`tsconfig.test.json` da extensão; o recibo precisa identificar comando,
retorno, hashes de inputs/outputs e do log. O TypeScript chama o teste
anterior com `LQEMU_F411_EDITOR_HAL_FIRMWARE` e `HISTORY_OUT` adicionais.
`publish_f411_editor_hal.py --report RELATORIO --output SAIDA_NOVA`
reconfere os resultados antes de criar o pacote textual.

[Manifesto e evidência](execucao/r03-f411-editor-hal/manifesto.json):
33 entradas; ZIP SHA-256
`a9510fd6e01a800f01ee7178b8b10a1e5bb12f0c745e6720b33be25bc3cab000`.
Inclui fontes próprios, relatórios, comandos, capturas resumidas, logs
funcionais e tentativas diagnósticas selecionadas. Não inclui binários,
SDK/HAL de terceiros, saída bruta de compilador ou logs/sensores do PC.

## Limites da conclusão

Foi ampliada a evidência de tempo virtual, reset lógico e instrumentos
na composição atual do editor. Não há medição de throughput, precisão
de ciclos físicos, placa completa, todos os periféricos, DMA nesta
campanha, som ao vivo ou soak prolongado da GUI. Não houve mudança de
produção de CPU/clock para atribuir ganho de velocidade ou perda de
memória. O ensaio também não certifica o framework HAL inteiro.

Continuam abertos o corpus final ampliado, fidelidade/hardware das sete
plataformas, IRQ100k em tempo real e causalidade histórica de 1,71×,
fatores globais FPGA/CLP/gráficos/áudio, lifecycle terminal/unload,
soak integrado e fonte/build/CI/notices/licenças independentes.
A meta integral da auditoria permanece ativa.
