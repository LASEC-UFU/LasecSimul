# Velocidade global — espera fixa e gráficos

A seleção de 1,00x/1,50x/2,00x/2,50x/3,00x agora remove `targetStepUs`, assim como Livre já fazia. Antes, uma espera fixa configurada anteriormente podia continuar limitando o avanço mesmo depois de selecionar um fator. A alteração acontece apenas quando o usuário escolhe uma velocidade; os parâmetros numéricos da integração permanecem próprios do solver.

Passaram a compilação da extensão e o controlador real com API VS Code simulada. O teste inicia cada fator com espera antiga de 1.000 µs e verifica sua retirada, além de seleção, cancelamento e medição. A configuração padrão continua 1,00x; Livre continua sendo zero na API de pacing.

O teste de gráficos com o Core recém-compilado passou nos seis fatores: valores e timestamps preservados, backpressure sem avanço além do horizonte retido, troca de fator durante retenção, pausa explícita, confirmação repetida e gerações novas no reinício. Essa campanha usa uma fonte constante e IPC real; não demonstra desempenho sustentado nem o conjunto FPGA/CLP/áudio.

Comandos, hashes e logs estão no [manifesto](execucao/r09-factor-pacing/manifesto.json). R09 permanece aberto para ampliar produtores, corpus e aceite global. A meta de cinco minutos virtuais em um minuto real a 5x depende da capacidade disponível; Livre não altera a escala dos timestamps virtuais.
