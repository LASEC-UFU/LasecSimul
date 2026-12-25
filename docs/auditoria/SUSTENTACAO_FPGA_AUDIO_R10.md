# Sustentação de FPGA/áudio e recursos dos processos

Avanço parcial de R09/R10 após a [consulta limitada Core/GHDL](CONSULTA_LIMITADA_FPGA_R10.md). Dois casos de 120 segundos medidos no executável principal real confirmaram aproximadamente **3,000x quando solicitado 3x** e **6,932x em Livre**, com aquisição a 48 kHz. Foram validadas 59.370.790 amostras, sem perdas detectadas nas páginas lidas. Este ensaio não é o soak prolongado da aplicação completa e não encerra a auditoria.

## Composição e medição

O mesmo Core/VPI privado já aceito executou o circuito clock de 50 Hz → FPGA com RTL próprio de encaminhamento → AudioOut de 48 kHz/1 MΩ e terra. Não contém MCU, CLP, gráficos, GUI ou reprodução no alto-falante. O consumidor Node solicita páginas e devolve ACK, usando o intervalo calculado pela extensão. Não houve compilação concorrente, nova montagem ou substituição do runtime instalado.

`benchmark-fpga-cadence.cjs --production-poll --soak` executa os fatores 3 e Livre sequencialmente, com cinco segundos de aquecimento e 60 janelas consecutivas de cerca de dois segundos por caso. As consultas de tempo virtual ficam entre timestamps monotônicos locais; a taxa ponderada usa a primeira e a última dessas consultas. Inicialização e encerramento ficam fora da janela; aquisição e monitoramento permanecem na carga medida. Cada fator tem um processo, sem repetições independentes.

| Solicitado | Tempo real medido | Tempo virtual medido | Taxa ponderada | Faixa das 60 janelas |
|---|---:|---:|---:|---:|
| 3,00x | 120,042 s | 360,125 s | 2,999998x | 2,9956–3,0060x |
| Livre | 120,042 s | 832,129 s | 6,931994x | 5,9861–7,8840x |

No caso 3x, cerca de seis minutos virtuais foram processados em dois minutos reais. O timestamp de cada amostra continuou sendo `ceil(indice × 1e9 / 48000)`, em vez de ser reescrito como tempo de parede. As medianas das primeiras/últimas dez janelas foram 2,99995x/3,00046x em 3x e 6,87671x/7,11130x em Livre. Não foi observada queda entre esses dois recortes; isso não prova ausência de throttling em outras condições.

O caso 3x leu 18.024.789 amostras; Livre leu 41.346.001. Os totais incluem aquecimento e finalização, portanto excedem a quantidade correspondente apenas às janelas medidas. Foram conferidos sequência, geração constante, tamanho de payload, `lost == 0`, timestamps exatos e tensões finitas, com níveis alto e baixo presentes. O maior saldo após uma página foi 2.739 amostras em 3x e uma em Livre; nenhum descarte foi usado para obter a taxa. Durações virtuais distintas não são comparadas por hashes integrais como se fossem o mesmo histórico. Os oráculos de forma de onda e históricos completos mistos permanecem nos gates anteriores.

## Memória e CPU da simulação

O novo monitor Windows usa APIs locais para acompanhar **somente o Core e seus descendentes GHDL**. Valida identidade de PID por tempo de criação e requer a presença de GHDL. O publicador conferiu que esses processos não mudaram durante as amostras utilizadas. Foram 59 amostras após o aquecimento por caso, cobrindo aproximadamente 117,28 segundos. Os intervalos são próximos de dois segundos; picos entre consultas podem não ser vistos.

| Caso / processo | Pico de working set amostrado | Variação da memória privada comprometida | CPU equivalente |
|---|---:|---:|---:|
| 3x / Core | 12,262 MiB | +1,047 MiB | 0,564 |
| 3x / GHDL | 12,449 MiB | −0,098 MiB | 0,479 |
| Livre / Core | 12,477 MiB | +0,164 MiB | 1,147 |
| Livre / GHDL | 12,445 MiB | −0,094 MiB | 0,916 |

CPU equivalente é a soma de segundos de CPU das threads do processo dividida pelos segundos reais amostrados; não é porcentagem do computador. Um processo com várias threads pode exceder um. Working set inclui páginas compartilhadas: somá-lo entre processos não fornece memória física exclusiva. O manifesto também guarda valores inicial/final e medianas por quarto da janela. O crescimento privado do Core em 3x permanece explícito; dois minutos não distinguem vazamento de expansão de heaps/caches nem demonstram estabilidade prolongada.

O consumidor Node, extensão/GUI, monitor, sensores térmicos e saúde global do PC não integram esses números. O monitor privado anterior foi preservado. Não se conclui que o computador está livre da causa dos travamentos anteriores.

## Registro progressivo do monitor

A campanha de 120 segundos usou a primeira versão do monitor, que mantinha suas amostras até o encerramento. Depois, o monitor passou a gravar um `samples.jsonl` privado com `flush` e `fsync` a cada consulta, antes de publicar o marcador de prontidão. Assim, amostras já gravadas podem ser examinadas se a campanha for interrompida; a última escrita ainda pode ficar incompleta. Não houve teste de reinicialização abrupta ou recuperação após perda de energia.

O controle automatizado `verify_monitor_journal.py` executou outro caso real, observou duas linhas JSON válidas enquanto o relatório final ainda não existia e confirmou que esse prefixo permaneceu intacto no journal final de oito amostras. O runner conferiu a igualdade de todas as linhas com o relatório final. A tentativa anterior de observação manual chegou após a finalização; a corrida positiva foi preservada, e o controle automatizado fornece a evidência de leitura antecipada. Nenhum journal bruto é incluído na publicação.

## Reprodução e evidência

Com a montagem privada aceita e GHDL no PATH:

```powershell
node extension/test/e2e/benchmark-fpga-cadence.cjs <assembly/report.json> <diretorio-novo> --production-poll --soak
python -B engine/integration/qemu-static/verify_monitor_journal.py --assembly <assembly/report.json> --output <outro-diretorio-novo>
```

O primeiro comando atual usa o monitor com journal. A campanha histórica preserva os snapshots executados antes desse ajuste; seus hashes são conferidos contra os inputs originais. `--soak-seconds=<par entre 10 e 3600>` permite ajustar a duração por caso; o valor padrão é 120. `--free-only` restringe a Livre. Esses comandos dependem da montagem e ferramentas já descritas, sem constituir bootstrap de checkout limpo.

[Manifesto](execucao/r10-fpga-soak/manifesto.json) e [evidência textual](execucao/r10-fpga-soak/evidencia-texto.zip): 16 entradas, SHA-256 do ZIP `bc35d9dbd740f13cc5024ac1a15fe030ed0540953848194a3b27b8d57ed1ce58`. Incluem fontes próprias, snapshots históricos, taxas, agregados dos processos e recibos SHA dos dados brutos privados. Não contêm binários, amostras brutas de recursos, `logPC.csv`, sensores ou logs privados de saúde do computador.

Continuam abertos: soak prolongado/RSS da composição completa, consumidor/GUI/áudio real, falhas/reinício e mil ciclos de sessão, IRQ100k em tempo real e causalidade de 1,714x, plataformas prioritárias/fidelidade física, distribuição, fontes/SDK, CI e licenças. A meta integral permanece ativa.
