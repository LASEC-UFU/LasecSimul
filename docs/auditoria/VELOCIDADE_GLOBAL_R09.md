# Velocidade global — espera fixa e gráficos

A seleção de 1,00x/1,50x/2,00x/2,50x/3,00x agora remove `targetStepUs`, assim como Livre já fazia. Antes, uma espera fixa configurada anteriormente podia continuar limitando o avanço mesmo depois de selecionar um fator. A alteração acontece apenas quando o usuário escolhe uma velocidade; os parâmetros numéricos da integração permanecem próprios do solver.

Passaram a compilação da extensão e o controlador real com API VS Code simulada. O teste inicia cada fator com espera antiga de 1.000 µs e verifica sua retirada, além de seleção, cancelamento e medição. A configuração padrão continua 1,00x; Livre continua sendo zero na API de pacing.

O teste de gráficos com o Core recém-compilado passou nos seis fatores: valores e timestamps preservados, backpressure sem avanço além do horizonte retido, troca de fator durante retenção, pausa explícita, confirmação repetida e gerações novas no reinício. Essa campanha usa uma fonte constante e IPC real; não demonstra desempenho sustentado nem o conjunto FPGA/CLP/áudio.

Comandos, hashes e logs estão no [manifesto](execucao/r09-factor-pacing/manifesto.json). R09 permanece aberto para ampliar produtores, corpus e aceite global. A meta de cinco minutos virtuais em um minuto real a 5x depende da capacidade disponível; Livre não altera a escala dos timestamps virtuais.

## CLP e FPGA real

A campanha posterior `test_global_speed_backends.py` compilou os testes CLP/FPGA e seus workers contra o mesmo grafo Core aceito, reutilizando explicitamente seus objetos comuns. O GHDL e o módulo VPI existentes foram identificados por SHA256; não se alega reconstrução do VPI nesta rodada. O runner recusa sucesso por teste pulado.

Passaram sete traces CLP (seis fatores e uma troca em execução), com 56 amostras, oito por trace. O teste confere timestamps de scan, ordem, saída do TON de 500 ms, pausa e igualdade entre fatores. A suíte também exercita instâncias independentes, falhas, retirada, modos de host e número de workers.

O FPGA foi executado com GHDL real, sem mock, em sete traces isolados e sete conectado ao CLP: 112 amostras no total. Os testes comparam o trace de cada fator e da troca em execução ao de 1x, incluindo contador, saída combinacional, scan CLP e reconhecimento do sinal conectado. Também passaram duas instâncias da mesma compilação com entradas e diretórios de execução independentes. Isso não demonstra ciclos físicos de FPGA nem capacidade sustentada a 3x.

Evidência: [manifesto CLP/FPGA](execucao/r09-plc-fpga/manifesto.json), comandos, logs completos, hashes do grafo e runner no mesmo diretório. Não houve alteração do produto nesta campanha; ela acrescenta evidência do estado atual. Permanecem abertos áudio, corpus misto com MCU e consumidor real integrado, cargas maiores e throughput prolongado.
