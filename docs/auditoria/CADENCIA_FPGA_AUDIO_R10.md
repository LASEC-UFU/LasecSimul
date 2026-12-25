# Cadência sustentada do Core com FPGA e áudio

Continuação: [consulta limitada Core/GHDL](CONSULTA_LIMITADA_FPGA_R10.md) investiga esta limitação e incorpora uma candidata após novos gates. Os números abaixo permanecem como medição anterior à mudança.

Avanço parcial de R09/R10. O executável principal real, com o par Core/VPI validado em [R02](PAR_CORE_VPI_R02.md), acompanhou os fatores de 1x a 3x no circuito FPGA sem áudio. Com aquisição de áudio a 48 kHz, ficou abaixo de 2x e 3x. O gate de velocidade do sistema completo permanece aberto.

## Método e escopo

`extension/test/e2e/benchmark-fpga-cadence.cjs` usa o CoreClient compilado, o resolvedor FPGA da extensão e o layout privado do pacote com espaços. O circuito contém um clock de 50 Hz e RTL próprio que encaminha a entrada à saída. A variante com áudio adiciona AudioOut a 48 kHz/1 MΩ e terra, com um consumidor que lê páginas de até 4.096 amostras e confirma ACK. Não há MCU, CLP, GUI, reprodução no alto-falante ou pipeline completo da extensão.

Cada processo separa 500 ms de aquecimento e três janelas consecutivas de aproximadamente um segundo. O tempo virtual vem de `getSimulationTime`; cada resposta fica entre duas leituras monotônicas locais. `audio-live-timing.cjs` calcula o fator observado e os limites inferior/superior impostos pelo tempo da consulta. Análise RTL, inicialização, pausa, Stop e encerramento ficam fora das janelas. O consumidor e as requisições IPC de aquisição permanecem dentro da carga medida.

Foram executadas sequencialmente três campanhas, sem compilação concorrente:

- **Baseline:** 12 casos, seis fatores × com/sem áudio, consulta a cada 1 ms quando não há mais páginas.
- **Perfil:** dois casos em Livre, com a instrumentação existente do Core ligada; execução separada da baseline.
- **Cadência da extensão:** 12 casos com o intervalo retornado pela função compilada `audioHistoryPollMs(rate, 48000)`: 40, 28, 21, 17 e 14 ms nos fatores de 1x a 3x, e 1 ms em Livre. Reutiliza essa função de intervalo; não executa o fluxo completo de áudio da extensão.

São 26 processos e 78 janelas curtas. Cada caso possui apenas um processo: as três janelas não são repetições independentes. Ordem fixa, aquecimento curto, interferência do host e variação entre janelas impedem atribuir ganho causal à diferença entre campanhas. Não houve nova compilação nem alteração do runtime instalado. GHDL externo no PATH continuou necessário; a primeira tentativa sem esse PATH falhou antes da medição e foi preservada no diretório temporário original.

## Resultados

Medianas das três janelas por caso; fatores observados, sem arredondar o solicitado para aparentar cumprimento. A tabela principal usa o intervalo calculado pela extensão.

| Solicitado | FPGA sem áudio | FPGA com áudio | Faixa com áudio |
|---|---:|---:|---:|
| 1,00x | 0,999x | 1,001x | 0,997–1,001x |
| 1,50x | 1,500x | 1,484x | 1,316–1,525x |
| 2,00x | 2,000x | 1,468x | 1,339–1,560x |
| 2,50x | 2,502x | 1,407x | 1,370–1,437x |
| 3,00x | 2,998x | 1,326x | 1,199–1,418x |
| Livre | 8,107x | 1,393x | 1,106–1,412x |

Na baseline de consulta a cada 1 ms, as medianas com áudio foram 1,000x; 1,285x; 1,317x; 1,354x; 1,303x e 1,316x, respectivamente. Sem áudio, Livre atingiu mediana de 8,461x. São observações deste fixture, sem comparação causal com o antigo IRQ100k ou com as durações totais de processo das campanhas anteriores.

Na campanha com o intervalo da extensão, foram lidas 1.327.616 amostras. Todas as páginas lidas respeitaram sequência contínua, `lost == 0`, geração constante, tamanho do payload e timestamps exatos `ceil(indice × 1e9 / 48000)`. As tensões foram finitas e incluíram níveis alto e baixo. O maior saldo não lido após uma página foi uma amostra. Os hashes registram os bytes de cada execução; durações virtuais distintas não são comparadas como históricos iguais. Esse teste não substitui os oráculos completos de forma de onda, retenção de dois leitores e cauda selada já registrados nas campanhas anteriores.

## O que o perfil esclareceu

No perfil separado em Livre, as medianas foram 8,548x sem áudio e 1,297x com áudio. O snapshot com áudio registrou 184.284 eventos, 214.551 passos, cerca de 22,2 ms em settle e 0,93 ms no solver, além de 3.347 requisições IPC e 417,9 ms nos handlers. A janela virtual medida com áudio foi aproximadamente 3,831 s, contra 25,559 s sem áudio. Não houve espera registrada por limite de avanço nessa execução.

Esses contadores usam a semântica de reset existente; não formam uma decomposição exclusiva do tempo de parede, nem medem diretamente a espera Core/GHDL. O solver não aparece como custo dominante nesse fixture. A aquisição acrescenta eventos na frequência das amostras e impõe mais fronteiras de avanço; a comunicação do consumidor também tem custo mensurável. Ainda falta isolar a espera do backend FPGA e os custos por evento/página antes de escolher uma otimização. A alteração da frequência de consulta, isoladamente, não demonstrou 3x com áudio.

## Reprodução e evidência

Com a montagem privada aceita e GHDL disponível no PATH:

```powershell
node extension/test/e2e/benchmark-fpga-cadence.cjs <assembly/report.json> <diretorio-novo> --production-poll
node extension/test/e2e/benchmark-fpga-cadence.cjs <assembly/report.json> <outro-diretorio-novo> --profile --free-only
```

Sem as flags, executa a baseline de consulta a cada 1 ms. O builder do par e sua cadeia de montagem estão documentados em R02; esses comandos não constituem bootstrap de um checkout limpo.

[Manifesto](execucao/r10-fpga-cadence/manifesto.json) e [evidência textual](execucao/r10-fpga-cadence/evidencia-texto.zip): 63 entradas, SHA-256 do ZIP `6b9d958e45811256cb14b898d946bac47121da49c8d17971c8f689b4a0818ef8`. Incluem três relatórios, snapshots dos três estágios do runner, RTL próprio e logs selecionados do Core. Cada relatório vincula o snapshot efetivamente executado; baseline e perfil antecedem as últimas opções da CLI. O publicador confere hashes dos demais inputs ainda presentes e do snapshot correspondente. Não contém binários, corpos de terceiros nem logs privados do computador.

A próxima investigação é separar o custo das fronteiras FPGA, eventos de amostragem e transporte de páginas, mantendo o relógio virtual e os dados. Permanecem abertos IRQ100k em tempo real e causalidade de 1,714x, fatores globais com MCU/FPGA/CLP/áudio/gráficos, soak/RSS, lifecycle completo, hardware prioritário, distribuição, fontes/SDK, CI e licenças. A meta integral da auditoria continua ativa.
