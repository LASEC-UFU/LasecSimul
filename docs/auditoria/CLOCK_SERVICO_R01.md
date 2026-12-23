# Clock dinâmico e HAL no serviço de um core

Esta etapa continua R01/R04 e não encerra a auditoria. A implementação adiciona clock dinâmico ao serviço de um core racional e consulta de deadline para idle. Serviços de dois cores continuam sem mudanças de clock; o caminho exclusivo permanece disponível.

O perfil conserva sua frequência de reset. O início de uma época sem bindings restaura essa frequência, preservando o instante nativo e a fase. As amostras temporais passam a informar a frequência em execução. O Core traduz relógios e deadlines pela origem da época, inclusive depois de Stop/Start com tempo local zero.

Planos que exigem clock são recusados antes da criação nativa quando falta a capacidade. Essa recusa pode retirar a raiz ainda não criada; falhas após a criação continuam pertencendo ao serviço e não autorizam liberar recursos ou reinicializar flags globais.

## Evidência obtida e gates restantes

O ensaio diagnóstico `test_service_clock.py` passou em 20 casos GCC/MSVC: perfis de 16 e 12 MHz, três recargas, mudança para 100 MHz, SysTick, preservação de contadores/saídas, chamada estrangeira, legado, dois cores e provedor anterior sem capacidade. O oráculo aritmético é independente das funções de conversão usadas pelo produto. A 12 MHz, as fases das três rodadas foram 2/3, 1/3 e zero; cada janela do SysTick a 100 MHz consumiu os 99 ciclos restantes esperados.

Esse diagnóstico reutilizou objetos nativos explicitamente. A reconstrução posterior compilou as 916 unidades de fontes relocadas, sem reutilizar objetos, e passou nos 20 clientes nativos/host GCC/MSVC em clocks legado e racional. O teste dedicado de clock foi repetido com essa DLL: 20/20 casos passaram.

O Core foi compilado em diretório novo (136 tarefas). Passaram 24 casos de grupo, 144 sessões lógicas, caminho exclusivo/IPC e dez suítes selecionadas. A campanha HAL passou em 14 casos: seis fatores (1/1,5/2/2,5/3/Livre) e duas origens iniciais, três execuções por caso, mais três execuções com salto de idle desativado e um controle do provedor anterior. Foram 39 execuções reais HAL a 100 MHz com Stop/Start, owner retido, identidades novas, RAM retirada e shutdown com join. RAM, bordas PC13, escritas, configuração e mudança de clock coincidiram integralmente com os traces exclusivos anteriores em cada execução. Isso valida ordem/tempo virtual nesse corpus, sem demonstrar capacidade sustentada dos fatores.

Também passaram 67 regressões exclusivas F411/F401, incluindo TIM2/USART2/DMA1, guards e stops, com traces anteriores iguais. O teste HAL exclusivo passou a exercer a recusa de clock com **dois cores**: um core agora é admitido. A mudança não relaxou o oráculo de tempo.

A compilação inicial do Core detectou acesso privado à época; foi corrigido por consulta de capacidade e a compilação foi repetida em diretório novo. O controle de recusa de capacidade inicialmente verificava a vida da RAM antes da destruição da tarefa cujo future já estava pronto; uma barreira no owner tornou essa observação posterior à retirada. A matriz completa passou após essa correção do harness.

Evidência pública: [manifesto](execucao/r01-service-clock/manifesto.json) e `evidence.zip` no mesmo diretório. O manifesto identifica fontes publicados, hashes, comandos, DLL e origens das campanhas. O arquivo compactado contém somente textos próprios/logs/receitas, sem payload de fornecedores nem binários.

Permanecem pendentes clock dinâmico de dois cores, reset enquanto ativo, falhas nativas parciais, corpus de entradas/DMA no serviço e soak ativo ampliado. A memória/custo do owner residente continua sendo a medição anterior; esta etapa não faz nova alegação de consumo. A precisão de timers nativos em ns/FP32 e a ausência de aceite físico continuam valendo.

Não há medição nova de throughput nesta etapa. IRQ a 100 kHz abaixo de tempo real, demais arquiteturas, distribuição/licenças, precisão física e velocidades globais continuam abertos.
