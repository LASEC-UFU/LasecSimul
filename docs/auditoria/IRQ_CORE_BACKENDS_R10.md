# IRQ100k no Core: exclusivo e serviço

Continuação: o [guarda para serviço de um core](PUMP_SERVICO_R10.md)
foi implementado e medido depois desta comparação. Os resultados abaixo
permanecem como referência anterior, sem misturar as duas séries.

Em 25/12/2026, o serviço de um core não reproduziu no circuito completo a
vantagem observada no [microbenchmark de grants nativos](CAMINHOS_GRANTS_NATIVOS_R10.md).
Nos 14 pares por compilador, a mediana das razões serviço/exclusivo foi
0,919951 no GCC e 0,900227 no MSVC: aproximadamente 8,00% e 9,98% menos
vazão, respectivamente. Não houve alteração de produção nem correção da
regressão IRQ100k. A meta integral da auditoria permanece ativa.

## Composição e resultado

Cada par executou o mesmo binário Core, firmware, descritor e DLL nos dois
modos. A DLL de produto ARM tem SHA-256
`6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb`,
sem hooks diagnósticos. O firmware é o contador próprio TIM2 IRQ100k já
vinculado à campanha de relógio; o clock desta composição é HSI de 16 MHz.
Não é a mesma composição histórica de 1,714x.

| Compilador | Mediana exclusivo | Mediana serviço | Pares com serviço mais rápido |
|---|---:|---:|---:|
| GCC | 0,278887x | 0,256378x | 1/14 |
| MSVC | 0,287548x | 0,257771x | 2/14 |

Cada processo aqueceu 100 ms virtuais e mediu outros 100 ms em Livre,
sem profiling. Foram 56 janelas, com ordem dos backends e dos compiladores
alternada entre pares. Todas confirmaram exatamente 10.000 interrupções
na janela, contador de aquecimento, IPSR 44 e paradas em 100 e 200 ms.
Não houve ampliação de grants: o circuito contínuo continua limitado a uma
instrução por fronteira admitida.

Os resultados variaram ao longo da série. Nos primeiros/últimos sete pares,
as medianas exclusivo → serviço foram:

| Compilador | Primeiro bloco | Segundo bloco |
|---|---:|---:|
| GCC | 0,290925x → 0,277805x | 0,278390x → 0,256238x |
| MSVC | 0,289905x → 0,259838x | 0,284695x → 0,257648x |

As razões individuais serviço/exclusivo variaram de 0,882135 a 1,042210
no GCC e de 0,879586 a 1,044039 no MSVC. Nenhum outlier foi descartado.
O owner usou o processador lógico 4, com afinidade restaurada em cada
processo aceito; o plano de energia permaneceu igual antes/depois.
Frequência efetiva, temperatura e interferência de outros processos não
foram isoladas. Não se atribui toda a diferença à API nativa isoladamente.

## Verificação funcional e diagnóstico separado

Antes da série medida, os dois compiladores passaram:

- Interface anterior do benchmark, com nove argumentos e backend exclusivo
  implícito; a seleção adicional é opcional.
- Dois backends com o firmware incorreto: os quatro processos negativos
  rejeitaram o contador inválido no aquecimento.
- Comparação byte a byte de toda a RAM de 128 KiB em 100 e 200 ms entre os
  dois backends, com timestamps e contagem de IRQ exatos. A captura ocorreu
  fora da janela cronometrada e em processos separados da série principal.
- Restauração da afinidade e retorno de `SimulationSession::shutdown()`.
  Esse encerramento não demonstra restart/unload global do backend.

Estados iguais nas duas fronteiras não provam igualdade de todo o trace
intermediário de MMIO/IRQ. Esse trace completo não foi comparado aqui.

Quatro processos adicionais, com profiling habilitado, mediram os contadores
internos separadamente. Seus tempos não entram nas medianas acima. Em ambos
os compiladores, para as mesmas 10.000 IRQs:

| Caminho | Eventos processados | Passos do Scheduler |
|---|---:|---:|
| Exclusivo | 160.002 | 150.002 |
| Serviço | 260.002 | 250.002 |

Há 100.000 eventos/passos adicionais no serviço. O código atual inicializa
`m_skipEmptyPump` somente no construtor exclusivo e a guarda correspondente
exclui qualquer `m_epoch`. Isso é compatível com os retornos adicionais,
mas não constitui isolamento causal de todo o custo. Amostragem do relógio
do serviço, validação de geração e coordenação também diferem entre os modos.
O diagnóstico orienta uma candidata específica e seus gates; não autoriza
apagar verificações de tempo ou aplicar o atalho a coortes.

## Build, fontes e reprodução

O benchmark ganhou seleção explícita `exclusive`/`service` e um caminho
opcional para o JSON de RAM. A invocação antiga permanece válida. O runner
novo preserva o comparador GCC/MSVC anterior e cria saídas próprias.

Os builds Core aceitos foram copiados para pasta nova antes de configurar
e compilar. Os dois arquivos alterados desde a referência — implementação
e header de `CheckedCpuService` — estão vinculados por hashes e snapshots.
Cada compilador teve nove passos de atualização. Permaneceram byte idênticos
141/142 objetos da referência GCC e 136/145 da referência MSVC; esses números
incluem objetos copiados que não integram necessariamente o benchmark.
O executável liga os 80 objetos comuns e a bridge do grafo atualizado.
É atualização incremental com reutilização, sem reconstrução nativa ou
alegação de rebuild limpo. As referências anteriores ficaram intactas.

As compilações GCC e MSVC terminaram antes dos testes funcionais e de tempo.
O limite foi dois jobs de compilação no total; os testes foram sequenciais.
As variáveis de controle são as mesmas nos dois modos: relógio racional,
idle horizon habilitado e `SKIP_EMPTY_PUMP=1`. Esta última variável só tem
efeito no exclusivo, conforme a restrição de implementação documentada.

```text
python engine/integration/qemu-static/benchmark_core_irq_backends.py --native-report <report.json-do-provedor> --output <pasta-nova>
```

O [manifesto](execucao/r10-core-irq-backends/manifesto.json) e o
[pacote textual](execucao/r10-core-irq-backends/evidencia-texto.zip)
conservam 863 entradas: fontes próprios, snapshots anteriores dos dois
arquivos Core, comandos, hashes, todos os logs da série e do diagnóstico,
estados da RAM e script de empacotamento. A primeira tentativa de empacotar
falhou antes de criar o ZIP por chave de caminho Windows curto/longo;
seu script foi preservado, e a versão aceita normaliza o caminho para
consultar os hashes. Não foi necessário repetir as medições.
Não há binários, corpos de SDK/QEMU ou logs privados do PC no pacote.

O próximo gate é isolar os retornos sem trabalho do serviço de um core,
com eventos simultâneos, mudanças de clock, cancelamento, observadores,
fronteiras MMIO e isolamento das coortes verificados. A troca simples para
o serviço foi descartada como otimização de IRQ100k nesta composição.
IRQ100k em tempo real, causa da amostra histórica, velocidades globais
FPGA/CLP/áudio/gráficos, sete plataformas/periféricos, fidelidade física,
lifecycle completo, soak/RSS, distribuição/CI e licenças continuam abertos.
