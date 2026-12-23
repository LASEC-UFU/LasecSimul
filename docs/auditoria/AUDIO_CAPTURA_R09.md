# Captura temporal de áudio no Core — R09

O requisito global continua sendo preservar o tempo virtual e os dados enquanto o usuário escolhe 1x, 1,5x, 2x, 2,5x, 3x ou Livre. A captura de áudio passa a ter um modelo nativo no Core; a reprodução sonora, sua política de aceleração e a integração do consumidor na interface continuam pendentes. Esta etapa não encerra R09 nem a auditoria integral.

Etapa posterior: [AUDIO_INTERFACE_R09.md](AUDIO_INTERFACE_R09.md) conecta a captura à janela, exporta WAV e reproduz uma cópia gravada com velocidade/tom selecionáveis. Também corrige e testa o reinício de um circuito DC sem mudanças entre execuções. Áudio ao vivo sincronizado e gravação contínua em disco permanecem pendentes; os resultados abaixo conservam o escopo da captura original.

## Contrato implementado

`outputs.audio_out` recebe dois terminais diferenciais, `in` e `gnd`, e carrega o circuito com a impedância configurada, de 8 Ω por padrão. O histórico guarda volts, sem normalização ou clipping de reprodução. O identificador de propriedade existente `frequency` configura a taxa inteira de amostragem entre 1 e 192.000 Hz; o padrão passa a 48.000 Hz. Valores válidos já salvos são preservados.

A grade é racional: a amostra de índice `n` ocorre em `origem + ceil(n × 10⁹ / taxa)` ns. Não se usa repetidamente um período inteiro arredondado. Somente soluções aceitas alimentam o histórico; a amostra no instante corrente permanece mutável até o tempo avançar ou ocorrer Stop. Assim, um consumidor não confirma prematuramente um valor que ainda pode mudar no mesmo instante virtual.

O buffer comporta 8.192 amostras. Com assinatura ativa, o mecanismo de retenção existente impede sobrescrever dados ainda não confirmados. Leitura não equivale a ACK; consumidores independentes precisam confirmar seus próprios prefixos. Sem assinatura, o histórico circular pode descartar a parte antiga, contabilizando a sobrescrita. Trocar a velocidade de parede não altera a taxa de amostragem virtual nem libera retenção. Reconfigurar a taxa com um histórico observado em andamento exige parar a captura.

O registro nativo cobre tanto a fábrica embutida quanto a criação após carregar a biblioteca de dispositivos. O plugin C legado continua com sua ABI própria; não se declara que seu estado bruto contém este histórico. O metadado de histórico é fornecido pelo Core nativo, incluindo `sampleRateHz`.

## Validação

O teste unitário verifica 570.207 amostras nas taxas de 1, 1.000, 44.100, 48.000 e 192.000 Hz, incluindo wrap do buffer, limite de timestamp, carga elétrica, valores especulativos, geração, cauda e proteção contra sobrescrita. Os positivos passaram em GCC e MSVC. Oito controles negativos foram rejeitados: arredondamento da grade para baixo, selagem prematura, publicação de solução especulativa e retirada da proteção de retenção, em ambos os compiladores.

A campanha integrada passou em 28 combinações: 44.100/48.000 Hz, seis fatores mais troca durante a execução, duas origens e duas épocas por combinação, totalizando 56 épocas. Cada época confere todos os timestamps racionais e as tensões de um circuito com fonte, resistor de 8 Ω e entrada de áudio de 8 Ω: 1 V, −1 V e 0,25 V em três trechos. As assinaturas rápida e lenta precisam receber os mesmos dados. A matriz verifica retenção, ACK inválido, pausa explícita, troca de fator sob retenção, Stop e geração nova. Os traces são comparados byte a byte por digest entre fatores, origens e épocas da mesma taxa.

O IPC real também passou após carregar a biblioteca de dispositivos: 8.191 amostras em 17 páginas, sem perda, com amostragem a 48 kHz e 1 V no circuito. Ler duas vezes não libera retenção; ACK de um prefixo não entregue é recusado; trocar para 3x mantém o bloqueio; reconfigurar a taxa com dados observados é recusado com o erro específico; Stop sela a cauda. O DLL C existente permaneceu identificado por hash e inalterado.

Passaram novamente 60 épocas AVR GPIO, 264 Timer0, 60 relógio C, 60 lógica C, 32 IPC e 12 casos F411. O grafo comum do Core foi reconstruído em diretório isolado. Durante os ajustes do fixture de áudio, seus objetos comuns foram reutilizados explicitamente e conferidos por hash. Não houve substituição de binários aceitos anteriores.

Na primeira preparação do teste, `runUntil(base)` foi tratado incorretamente como simples posicionamento do relógio, mas esse método já inicia uma execução e sua aquisição. O fixture agora abre uma época de taxa sem assinaturas em `base` e somente depois conecta os consumidores. Também aguarda o limite efetivo do buffer; o indicador de espera pode ser transitório durante a admissão inicial. Os testes continuam exigindo imobilidade do tempo enquanto o consumidor lento não confirma o prefixo. O primeiro cliente Python IPC foi corrigido para não executar leitura e escrita concorrentes sobre um pipe Windows síncrono.

Também passaram os quatro testes existentes de filtro de histórico, analisador lógico vetorial, fontes/medidores e gravador de sinais. Os 80 objetos comuns do Core permaneceram idênticos durante essa verificação. A comparação dos digests confirmou igualdade dos 56 traces entre fatores, origens e épocas, por taxa.

## Evidências publicadas

- [Construção inicial isolada](execucao/r09-audio-core-built/publication.json): configuração, dependências, fontes, build e execução inicial. A execução inicial falhou no fixture descrito acima; não é o aceite final.
- [Matriz final do Core](execucao/r09-audio-core/manifesto.json): reconstrução incremental do fixture e matriz completa aprovada, com os 80 objetos comuns reutilizados sem mudança.
- [GCC/MSVC e controles negativos](execucao/r09-audio-controls/manifesto.json).
- [IPC final](execucao/r09-audio-ipc/manifesto.json).
- [Comparação dos traces e regressões de instrumentos](execucao/r09-audio-regressions/manifesto.json).

Cada diretório contém comandos, hashes e logs textuais em JSONL, com vínculo dos bytes originais aos publicados em `publication.json`. Os caminhos do repositório são normalizados como `@REPO@`. Binários, dependências externas e registros de diagnóstico do computador não integram a publicação. Esta evidência ainda depende dos providers e toolchains identificados; não resolve sozinha o pacote reconstruível de R02.

## Pendências

Faltam reprodução e fila do dispositivo de áudio, escolha explícita da política de pitch/velocidade, consumidor integrado à interface, exportação e ensaios com sinais e produtores mistos MCU/FPGA/CLP. Esta implementação não demonstra throughput sustentado em tempo real, a 3x ou no modo Livre. Os demais gates de hardware, desempenho, fidelidade e distribuição da auditoria permanecem abertos.
