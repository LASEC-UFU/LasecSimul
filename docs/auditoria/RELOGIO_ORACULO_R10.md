# Oráculo inteiro do relógio e baseline IRQ atual — R04/R10

A entrega desta etapa é uma validação independente das conversões racionais e uma nova medição funcional de IRQ no Core atual. O relógio de produção conserva os bytes aceitos na etapa anterior (`time.c`, SHA-256 `8b3e61d5540412f919ed06cae84c8ca48343840bc4e781277cbdb421405bbe60`). A auditoria integral permanece ativa.

## Oráculo e controles

`engine/integration/qemu-static/test_clock_product.py` compila DLLs C11 privadas em GCC e MSVC Release. Compara avanço, borda, orçamento inclusivo, orçamento estrito e ciclos até o deadline contra expressões Python com inteiros de precisão arbitrária. A expressão independente subtrai a fase antes da divisão; não copia a divisão longa, o empréstimo de resto ou a correção de fase da implementação C. Também confere preservação do estado/saída em erro e ausência de mutação nas consultas.

São 53.420 casos por variante/compilador: 3.420 combinações dirigidas e 50.000 casos de semente fixa. Incluem operandos em torno de 2³² e do ponto de overflow do produto, `UINT64_MAX`, origem perto de `INT64_MAX` reservado, fase zero/máxima, 16/12 MHz, razões gerais até 10¹⁵, deadlines exatos/anteriores/reservados e estados inválidos. O conjunto cobre produtos que exigem a divisão longa e resultados recusados por overflow. Não é enumeração de todo o domínio ou prova formal.

Passaram as quatro combinações baseline/candidato × GCC/MSVC: 1.068.400 comparações de operações no total, além das verificações de estado e saída. Na campanha final os fontes baseline e candidato são idênticos: isso valida o código mantido, sem alegação de melhoria de velocidade.

Oito controles negativos foram detectados, quatro por compilador: aceitar avanço zero antes de validar o estado; deixar um orçamento estrito atingir a borda; truncar produtos largos em 64 bits; e perder o carry quando a soma das fases iguala o denominador. Os controles são cópias privadas e não alteram providers ou instalações. O runner recusa Python `-O`, exige um commit baseline imutável, congela fontes/header e verifica hashes ao terminar.

## Experimento de desempenho recusado

Foi ensaiado um caminho especial para `cycles == 1`, calculando diretamente quociente/resto do período. A equivalência passou no oráculo e nos controles. Na medição com a thread diagnóstica fixada na CPU lógica 4, sete pares em ordem alternada observaram:

| Kernel, ns/chamada | GCC anterior → candidato | MSVC anterior → candidato |
|---|---:|---:|
| Avanço de um ciclo | 18,874 → 17,478 | 21,582 → 19,142 |
| Borda de um ciclo | 19,349 → 18,352 | 23,460 → 20,861 |
| Orçamento curto | 5,598 → 7,091 | 6,712 → 6,718 |
| Orçamento com produto largo | 251,394 → 263,700 | 255,566 → 255,384 |

O ganho nos primeiros kernels coexistiu com perdas em GCC; por isso o candidato foi retirado. A alteração direta era no avanço, enquanto o orçamento era compilado na mesma unidade: a causa exata da diferença entre os códigos gerados não foi isolada. Não se atribui essa diferença a uma alteração semântica do orçamento nem a problema de hardware.

Ensaios exploratórios sem afinidade tiveram dispersão inclusive em operações inalteradas. O runner agora fixa somente sua própria thread durante o microbenchmark e restaura a máscara original em `finally`. O controle final com fontes idênticos permaneceu próximo na maioria dos kernels, mas ainda teve variação, por exemplo 5,656 → 5,941 ns no orçamento curto GCC. Afinidade não controla frequência efetiva, cache ou toda carga externa. Tempos de kernels são evidência local para seleção de candidatos; não são ganho de IRQ ou da aplicação.

## IRQ no Core atual

`benchmark_checked_irq.py` conferiu fontes, dependências, ferramentas, providers, objetos e artefatos do Core aceito em [IPC_HISTORICO_R09.md](IPC_HISTORICO_R09.md). Reutilizou os 80 objetos comuns e o arquivo estático, compilando somente o cliente do benchmark. Nenhum diretório de build aceito foi reconstruído. A primeira tentativa recusou `time.c` com finais de linha CRLF após a restauração do experimento; a execução aceita usa novamente o SHA LF original do manifesto.

O provider ARM é o mesmo artefato corrente (`38b1f70ed7f02cf2f94425bf1268f4b7c8bd1d06ce3948e24f3cdff41f422f27`). O fixture usa HSI nominal de 16 MHz, SysTick/WFI, fator Livre, owner na CPU lógica 4 e 100 ms virtuais de aquecimento mais 100 ms medidos. Sete processos por frequência alternam a ordem das frequências; os contadores são exatos em todas as janelas e a afinidade é restaurada. A instrumentação fica desligada nas medições.

| IRQ | Mediana observada | Atendimentos por janela |
|---|---:|---:|
| 1 kHz | 18,0721x | 100 |
| 10 kHz | 2,4783x | 1.000 |
| 100 kHz | **0,2534x** | 10.000 |

As sete medições de 100 kHz foram 0,25340x; 0,25102x; 0,25459x; 0,23382x; 0,25398x; 0,25061x; 0,25382x. O firmware com contador deliberadamente incorreto foi rejeitado. O diagnóstico separado com profiling confirmou 10.000 atendimentos, 260.002 eventos e 250.002 passos; seus tempos não entram na mediana. O ensaio curto de 1 kHz tem poucos milissegundos de parede e maior sensibilidade ao host; não é certificação de throughput sustentado.

Essa composição checked, o contrato por instrução e o firmware não são os mesmos da observação histórica 1,11x/1,71x. Não há comparação causal com aqueles números. IRQ100k continua abaixo de tempo real e a regressão solicitada permanece aberta. A opção experimental de suprimir pump vazio conserva seu padrão desligado; nenhum grant, deadline ou tolerância temporal foi ampliado.

## Reprodução e próximo gate

Os relatórios, comandos, fontes privados dos experimentos e logs textuais estão em [r10-relogio-oraculo](execucao/r10-relogio-oraculo/). `publication.json` vincula os hashes dos bytes originais/publicados; os fontes congelados identificam também o candidato recusado. Os textos publicados usam LF, com normalização do caminho do repositório; os hashes originais preservam essa distinção. Binários, dados de áudio, perfis de navegador e diagnóstico privado do PC permanecem fora do pacote.

Reproduzir a validação com `python engine/integration/qemu-static/test_clock_product.py --baseline-ref 6ecc794f825572a5228388d2dc95fe02124b247c --output <pasta-nova>`. Para repetir um experimento sem editar o produto, passar `--candidate-source <copia-privada-time.c>`; o runner preserva a cópia e seu hash. Os comandos exatos do benchmark IRQ estão em `irq-commands.json`; o runner exige o manifesto completo do Core e todos os artefatos referenciados.

A evidência orienta o próximo trabalho para o custo da fronteira nativa e a execução limitada por acessos observáveis, conforme [FRONTEIRA_MMIO_R04.md](FRONTEIRA_MMIO_R04.md). Suspensão antes de MMIO, RAM/estado observável, entrada de IRQ, DMA, clock e cancelamento ainda exigem implementação e comparação de traces antes de ampliar grants. Hardware/ISA/periféricos prioritários, áudio contínuo, corpus misto MCU/FPGA/CLP, 3x sustentado, soak e distribuição reconstruível continuam no objetivo integral.
