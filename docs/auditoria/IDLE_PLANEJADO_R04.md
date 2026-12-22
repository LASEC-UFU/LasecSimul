# WFI por deadline nativo — R04/R10 parcial

O caminho checked exclusivo deixa de despachar um ciclo de CPU por vez durante WFI. Uma capacidade opcional consulta o próximo deadline nativo; o driver contabiliza o período dormindo somente quando o Core aceita o instante correspondente. Instruções e acessos MMIO continuam usando as fronteiras existentes. Não há descarte de IRQ, mudança do clock físico para acelerar a simulação ou aprovação de fidelidade de silício.

## Resultado medido

Comparação no **mesmo executável Core, provedor, firmware e descritor**, variando somente `LASECSIMUL_LQEMU_IDLE_HORIZON=0/1`. Firmware próprio em HSI nominal de 16 MHz, TIM2 com espera WFI, Livre, sete pares intercalados por frequência, ordem dos caminhos alternada. Ambos os caminhos usam a mesma janela por frequência: 1 s virtual a 1 kHz, 500 ms a 10 kHz e 100 ms a 100 kHz; o aquecimento é de 100 ms virtuais. Profiling fica desligado nas 42 medições. Afinidade do owner na CPU lógica 4 é restaurada antes do encerramento; Ryzen 9 5950X, plano Balanced preservado.

| Carga | Mediana por ciclo | Mediana por deadline | Razão entre medianas |
|---|---:|---:|---:|
| IRQ 1 kHz | 0,03820x | 22,57133x | 590,82 |
| IRQ 10 kHz | 0,03819x | 2,57816x | 67,50 |
| IRQ 100 kHz | 0,03610x | 0,25908x | 7,18 |

O ganho é específico desse recorte que dorme entre IRQs. **100 kHz ainda está abaixo de tempo real**. O teste não comprova 3x em qualquer firmware/PC, gráficos, FPGA, CLP ou áudio. Também não compara causalmente estes resultados com os 1,11x/1,71x históricos de outro backend, clock e firmware. O caminho acordado ainda usa grants contínuos de uma instrução e precisa de profiling próprio antes de ampliar orçamento.

Em dois diagnósticos separados, com profiling a 100 kHz, os eventos caíram de 3.230.001 para 260.002 e os passos de 3.210.001 para 250.002 em 100 ms virtuais. São cerca de 92% menos eventos, sem reduzir os 10.000 atendimentos exigidos nessa janela. Esses diagnósticos não entram nas medianas sem profiling. O host não teve frequência efetiva nem toda carga concorrente controladas; os valores completos e sua dispersão estão preservados.

## Contrato implementado

`cpu_idle.h` publica `lq_cpu_idle_api`, versão 1, com relógio próprio, fase/frequência, próximo deadline nativo e indicação de ausência de trabalho pendente. A consulta não avança tempo/ciclos, não despacha timers e não limpa pendências. Mantém as recusas por owner/reentrada e preserva as saídas em erro. A tabela checked v2 permanece com ABI `32/40/176`.

O suporte inicial é racional e exclusivo. O serviço compartilhado continua no caminho anterior; relógio legado e DLL sem a capacidade também usam fallback. `CheckedCpuScheduler` exige adesão explícita ao planejamento de idle: a `McuComponent` fornece as notificações de entrada necessárias. Clientes de baixo nível que usam IRQ diretamente mantêm o comportamento anterior por padrão. A variável `LASECSIMUL_LQEMU_IDLE_HORIZON=0` permite repetir o controle por ciclo no mesmo binário.

O salto termina no menor limite entre evento relevante do Core, deadline nativo e intervalo máximo de manutenção de 1 ms. Esse intervalo limita o atraso de contabilização/publicação do CPU dormente; não arredonda o deadline do produtor nem cria uma latência de IRQ de 1 ms. Tensões aceitas, mudanças de periféricos e IRQs explícitas acordam o owner antes disso. A posição nativa publicada pode permanecer anterior ao tempo do Core durante o período dormindo, até sua contabilização; acesso de depuração/observação mais amplo ainda tem gates próprios.

Antes de uma entrada externa, o driver contabiliza o prefixo dormindo até a borda anterior. Na borda de admissão, publica a entrada e deixa o último ciclo para a primeira instrução do tratador quando há trabalho pendente; se não há trabalho externo, esse ciclo continua sendo idle e pode disparar o timer nativo. Uma primeira versão consumia esse ciclo antes da IRQ e atrasou o TIM2 em 10 ns. O oráculo recusou os traces; a ordem foi corrigida, sem aumentar tolerâncias.

Mudanças de tensão de um passo MNA provisório apenas marcam trabalho pendente. A solicitação de despertar ocorre no callback de **entradas aceitas** da Session, depois do commit do passo. Isso evita transformar uma tentativa elétrica rejeitada em IRQ. Tarefas do owner podem interromper um horizonte longo do Scheduler antes de consumir um evento posterior; o callback de CPU continua depois do settle aceito.

## Validação vinculada

| Ensaio | Resultado |
|---|---|
| Reconstrução nativa | 916 unidades e 2.462 dependências verificadas; nenhum objeto nativo antigo reutilizado |
| Clientes nativos/serviço GCC e MSVC, legacy/rational | 20 execuções, incluindo ABI e consulta sem efeitos/reentrada/owner |
| Cliente Core de consulta | 12 casos, fase 12 MHz confrontada com relógio e contador, 16 leituras sem avanço, previsão do despertar e fallback antigo |
| Core/circuito/IPC e suítes selecionadas | 41 execuções do grafo novo, incluindo grupos, Stop/Start e dez suítes |
| HAL F411/F401 | 67 casos com traces integrais selecionados iguais aos marcos anteriores |
| Entradas elétricas/adaptação | 12 casos nos fatores/origens; nenhum IRQ antes da tensão aceita; variante privada antecipada foi recusada |
| SysTick nativo a 100 kHz nominal | 52 casos GCC/MSVC, 16/12 MHz, fatores/origens e controle por ciclo; 199 observações por caso com timestamps iguais entre caminhos |
| Serviço compartilhado, idle/IRQ/cancelamento | 144 casos, 864 bindings lógicos, preservando seu caminho anterior |
| Scheduler focado | quatro execuções GCC/MSVC, incluindo interrupção do horizonte por tarefa do owner |

O teste SysTick confronta cada escrita observada do ISR com um cálculo separado do contrato nativo existente: período em ponto fixo FP32 de nanossegundos, slot inicial de reload e borda de CPU. A 12 MHz, esse modelo retido arredonda o período estacionário deste caso para 9.999 ns, não 10.000 ns. A consulta e o salto preservam esse comportamento, também comparado ao controle por ciclo. Não se promove isso a precisão física nem se declara resolvida a migração de timers racionais de R04. Uma tentativa inicial que exigia espaçamento ideal de 10.000 ns foi corrigida após confrontar a política do modelo; o diagnóstico permanece arquivado.

Provedor reconstruído: SHA256 `05bb2a7fed741ae191f06e746c74ede7ffea7b997c6660cbe30fb19f85a6c1a4`. O [manifesto](execucao/r04-idle-planning/manifesto.json) e o [ZIP textual](execucao/r04-idle-planning/evidence.zip) vinculam fontes, comandos, logs e tentativas corrigidas. Binários, objetos, firmware e payload de fontes externos não integram o ZIP. O cache JIT continua configurado com 1 GiB; este marco não reduz esse custo nem altera os cinco artefatos protegidos.

Reprodução: `test_service_api.py --full --time-matrix` reconstrói o provedor; os runners de idle, HAL, consulta, entradas e SysTick indicados no manifesto descrevem suas entradas com `--help`. `benchmark_checked_irq.py --smoke` compila o executável e verifica seu contador negativo; `benchmark_checked_idle.py --built ...` faz os pares sem compilações concorrentes. A evidência declara o reuso dos objetos Core para executáveis suplementares.

## Pendências

R01/R04/R09/R10 permanecem parciais: clock/reset e idle planejado no serviço compartilhado, observação/debug durante a parada, outros produtores/IPs, precisão temporal e falhas por fase, throughput do caminho acordado, distribuição reconstruível e aceite global de velocidades. LX6/LX7, AVR e SAM3X também continuam no objetivo integral. O próximo avanço de lifecycle deve permitir o F411 HAL com clock dinâmico atravessar Stop/Start do serviço, sem reabrir registries terminais.
