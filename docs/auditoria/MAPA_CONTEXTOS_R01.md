# R01: propriedade atual e próximo experimento

O provedor reconstruído ainda inicializa uma máquina QEMU global e permite um runtime nativo por processo. Este mapa é inspeção do código, não implementação de suporte a duas CPUs.

| Domínio | Estado atual | Consequência para o experimento |
|---|---|---|
| `arm_instance.c` | Configuração, host/HostIo, runner, mapa, CPU e fase pertencem à instância | Preservar isolamento existente e testar dois conjuntos distintos |
| `arm_core.c` | ARMv7M/NVIC/SysTick, MemoryRegion, Clock e registros de retirada pertencem ao core; `core_runtime_used` é global | Separar lifetime do serviço e do core antes de retirar a recusa |
| `arm_runtime.c` | Imagem, instância, fibras host/owner, thread I/O e semáforos pertencem ao runtime | A relação atual 1 runtime → 1 máquina precisa de uma fronteira explícita |
| Bootstrap/posse | `active_runtime`, `runtime_claimed`, `current_machine`, `first_cpu`, BQL/RCU e contexts TCG participam do serviço global | Não reinicializar claims isoladamente; inventariar referências e donos |
| Execução | `current_cpu` é TLS; fibras, owner e acesso ao cache de TB dependem do contexto ativo | Troca de CPU precisa restaurar posse e validar acesso ao contexto correto |
| Tempo | Timers, relógio virtual e icount nativos coexistem com tempo do Core | Primeiro experimento pode compartilhar relógio; não presumir relógios independentes |
| Fechamento | `qemu_cleanup` e retirada de contextos/cache/RCU são terminais ao serviço atual | Fechar um contexto não pode encerrar o serviço de outro |
| Tipos/classes | Registros/classes imutáveis podem ser compartilhados | Não duplicar tudo por associação ao estado mutável |

A primeira prova proposta é criar duas CPUs nativas durante um único bootstrap, com ROM/RAM e registradores distintos. Alternar execução de forma explícita e limitada, verificar PCs/r0 e ausência de escrita cruzada, recusar transições inválidas e fechar o conjunto sem referências pendentes. O caminho atual permanece como referência.

O [experimento privado](EXPERIMENTO_DOIS_CONTEXTOS_R01.md) foi implementado depois deste mapa inicial: dois cores reais executaram com registradores/RAM/MMIO distintos no mesmo serviço; o close de um contexto foi recusado e o peer continuou. Não houve teardown completo. Isso não aprova WFI, IRQ, reset individual em operação combinada, clocks independentes, 1.000 sessões ou multi-MCU do produto; cada um exige prova própria. Se a separação custar mais que isolamento por processo, comparar transporte/causalidade/desempenho antes da decisão de produção.

As [observações já executadas](CONTRATO_SESSOES_R01.md) continuam válidas: sessões isoladas por processo funcionam; segunda sessão no mesmo processo é recusada. A [reconstrução R02](RECONSTRUCAO_NATIVA_R02.md) fornece uma base recompilável para o próximo experimento, sem alterar esses resultados.

O [experimento posterior de encerramento](ENCERRAMENTO_GRUPO_R01.md) provou retirada de mapas/AS de um contexto com peer executando e liberação dos dois objetos depois da saída terminal do owner. Revelou outra posse compartilhada: RR fornece o mesmo `thread`/`halt_cond` a duas CPUs, mas os finalizadores liberam esses campos por CPU. O fixture separa os metadados somente após saída permanente do owner e considera objetos ainda vivos fora da lista nativa. Isso não autoriza liberar uma CPU enquanto o RR mantém referências nem reiniciar o serviço terminal.

A [fronteira de sessão implementada](SESSOES_REUTILIZAVEIS_R01.md) preserva CPU/core/AS no serviço e drena apenas o binding da sessão antes da reutilização. O handle tem seu próprio gate e pode permanecer fechado enquanto uma nova sessão usa a CPU; handles não são reciclados com possíveis usuários tardios. Depois de todas as sessões, o protocolo terminal libera o grupo. A promoção ao backend/host ainda precisa publicar a capacidade e definir tempo/horizonte; a API normal não foi declarada reutilizável.

A promoção posterior está registrada em [SERVICO_PUBLICO_CORE_R01.md](SERVICO_PUBLICO_CORE_R01.md): bootstrap e autoridade de domínio agora têm implementação no produto, com API opcional de serviço e host real do Core. A autoridade permite admitir o segundo core durante bootstrap e encerrar o grupo próprio, sem retirar a recusa conservadora dos demais chamadores. São um ou dois cores M4 no serviço único e terminal; a integração ao Scheduler e os gates de falha/tempo ainda não foram aprovados.
