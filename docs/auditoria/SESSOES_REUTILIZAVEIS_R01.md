# R01: fronteira interna de sessões reutilizáveis

Foi implementada uma API interna de sessão sobre a instância ARM existente, em [arm_session.h](../../engine/cpu/tcg/arm_session.h) e [arm_instance.c](../../engine/cpu/tcg/arm_instance.c). A CPU/core/address space pertencem ao serviço; host, mapas, gate e contador de execução pertencem ao binding da sessão. Fechar uma sessão não encerra o serviço nem libera os objetos que o RR ainda referencia.

Isso é implementação do componente nativo, validada em um serviço privado de dois cores. A API checked pública e o Core ainda não usam essa fronteira e continuam exclusivos/terminais. Não se marcou R01 completo.

## Contrato implementado

- `prepare`: drena o binding anônimo inicial, com todos os usuários legados e produtores externos excluídos. Retorna `EAGAIN` enquanto as referências aos mapas não tiverem terminado.
- `open`: aceita somente CPU dormente, copia o novo host e publica um handle próprio. Não executa firmware. O chamador mapeia/carrega/reseta antes de rodar. Não muda modelo/perfil físico do core.
- `call`: seleciona/restaura a CPU no owner e impede reentrada entre sessões. O callback devolve o controle fora de BQL e não pode reter a instância emprestada.
- `request_exit`: é o pedido concorrente especial. Seu gate pertence ao handle da sessão, separado do gate reutilizável da instância.
- `close`: fecha admissão, aguarda pedidos já admitidos sem bloquear, limpa IRQ/debug/timer por reset do binding, retira mapas e aguarda a confirmação RCU. `EAGAIN` conserva host/backing e progresso. Sucesso deixa CPU dormente e handle fechado.
- `release`: libera o handle fechado somente depois de o chamador excluir **todos** os seus usuários, inclusive pedidos tardios recusados. Limpa o ponteiro; repetir com ponteiro nulo é válido.

O handle fechado pode ser mantido enquanto a mesma CPU recebe outra sessão. Ele não conserva acesso à instância e seu gate permanece fechado; um pedido nesse handle não alcança a nova sessão. Só os recursos internos de binding são reinicializados depois do drain. Nenhum claim global QEMU é zerado ou reaberto.

O close de sessão limpa níveis externos de IRQ, reseta CPU/NVIC/SysTick/DWT usando os mecanismos existentes, remove breakpoints/watchpoints e single-step e zera o contador próprio do binding. O reset de sessão é diferente do reset de sistema do firmware, cujo contrato preserva níveis externos. Relógio virtual do circuito, ligações externas, debugger global e produtores estrangeiros continuam exigindo coordenação do serviço: o componente não os destrói por suposição.

Ao terminar as sessões, o protocolo terminal pode fechar uma instância dormente por um binding vazio e não publicado. A prova anterior de saída permanente do owner e liberação do grupo continua sendo a referência para os objetos nativos.

## Prova nativa

O [runner](../../engine/integration/qemu-static/test_session_pool.py) usa o bootstrap e o encerramento terminal privados anteriores, mas compila o componente `arm_instance.c` atual e seus headers. O fixture adiciona apenas uma chamada de instrumentação após a admissão de pedido e um observador da confirmação de mapas. O coletor remove essas adições e compara os demais bytes ao fonte de produção; não substitui a implementação por um mock.

Em cada worker positivo, o mesmo serviço mantém **dois objetos CPU emulados persistentes**, executados pela mesma thread proprietária. O campo `physicalCpus=2` do fixture conta esses objetos, não CPUs físicas do PC. Uma sessão do peer permanece ativa enquanto o outro core recebe 64 sessões sucessivas, com código, ROM, RAM e opaque de callbacks novos. São 65 handles de sessão no worker, sem reinicializar QEMU ou criar outro processo para cada sessão.

Após cada close, ROM/RAM/opaque antigos recebem `PAGE_NOACCESS`. A sessão seguinte executa com novo código e callback/época, e o handle antigo tenta pedir saída e ler registrador. Depois dessa prova, o handle antigo e os buffers são liberados. O peer atualiza um registrador por rodada e conserva RAM/callbacks próprios. No caso equilibrado, executa também três branches reais por rodada para receber tempo de CPU correspondente ao do outro core.

| Caso | Evidência exigida |
|---|---|
| Normal | 64 rebindings, 64 instruções adicionais do peer, MMIO/código/RAM novos, handle antigo recusado |
| Referência externa a uma MemoryRegion | close retorna `EAGAIN`, reopen retorna `EBUSY` com saída preservada; soltar o pin permite continuar |
| Época errada no opaque | comparação de callback reprova, processo 74; controle negativo |
| Pedido concorrente admitido e retido por barreira | close retorna `EAGAIN`; pedido tardio é recusado; liberar a barreira e juntar a thread permite fechar e reutilizar |
| Escalonamento propositalmente desequilibrado | orçamento zero na fronteira nativa é registrado; o harness executa trabalho real do peer antes de retomar o core adiantado |
| Hold de relógio ainda ativo | close retorna `EBUSY` antes de fechar admissão; a sessão continua utilizável para soltar o hold e depois fechar |

A thread concorrente também tenta call/close: ambos retornam `EPERM` e preservam o canário da leitura. Em cada sessão, reentrada retorna `EBUSY`, a segunda abertura no mesmo core é recusada com saída preservada e o close é repetido com sucesso. Antes de encerrar cada binding, o fixture deixa IRQ, breakpoint, watchpoint, single-step e SysTick configurados; a próxima abertura verifica os estados de reset. SysTick é conferido pelo registrador MMIO de reload e pelo controle apropriado a um core sem refclk externo: o bit CLKSOURCE permanece 1, legitimamente.

São cinco workers positivos, cada um com 65 sessões no mesmo serviço, e um controle negativo. As repetições entre workers são processos novos, mas as 64 sessões dentro de cada worker usam o serviço persistente. O grupo nativo é encerrado uma única vez ao final de cada caso positivo, com join de I/O/RCU e liberação de TCG/objetos/backing.

O [manifesto](execucao/r01-session-pool/manifesto.json) vincula o [ZIP textual](execucao/r01-session-pool/evidence.zip), a reconstrução completa de 916 unidades, snapshots próprios e os diagnósticos. Os diagnósticos reutilizaram objetos com hashes conferidos; não recebem o rótulo de rebuild completo. A primeira tentativa reprovou por uma expectativa incorreta do fixture sobre CLKSOURCE; a correção preservou o bit obrigatório e passou a ler o reload pelo MMIO efetivo.

Um primeiro build completo também reprovou na sessão 55: o harness distribuía quatro instruções ao core reciclado e uma ao peer. A captura mostrou orçamento concedido zero, core a 13.875 ns e mínimo global a 3.875 ns, sem timer pendente. O produtor limita a vantagem de uma CPU a `ICOUNT_CPU_QUANTUM_NS` (10.000 ns). Repetir a mesma chamada não faz o peer avançar. A versão final mantém esse limite: distribui trabalho equilibrado no caso normal e conserva um controle desequilibrado que detecta a fronteira e executa oito branches do peer antes de tentar novamente. Nenhum clock ou orçamento nativo foi elevado para ocultar a recusa. Isso valida esse caso de escalonamento, não a causalidade geral do circuito.

O teste de hold encontrou uma falha na primeira implementação: o close fechava a admissão antes de verificar o hold e devolvia `EBUSY`; a sessão já não aceitava a chamada necessária para liberá-lo. O diagnóstico reprovado está preservado. A versão final faz essa preflight no owner antes da transição irreversível, e o teste exige sessão utilizável, admissão ainda aberta, liberação do hold e posterior close completo. Depois de iniciada a drenagem, a operação continua irreversível e retomável, sem restaurar `READY` por timeout.

As 12 observações GCC/MSVC da API normal também passaram na DLL candidata, mantendo suas recusas anteriores. A compilação do provedor nativo é GCC/MinGW. A DLL aceita e os cinco artefatos protegidos mantêm seus hashes. `arm_instance.c` e `arm_instance.h` do worktree mudaram intencionalmente; o manifesto lista suas diferenças em relação aos bindings antigos, sem reescrever manifests históricos. O header `arm_session.h` é novo.

```powershell
python engine/integration/qemu-static/test_session_pool.py `
  --baseline "$PreviousTwoContextExperiment" --output "$FreshExperiment" `
  --descriptor "$DescriptorF405v3" --rounds 64 --full --jobs 16
```

## Integração e limites restantes

O componente depende de owner único, perfil físico estável, produtores externos excluídos e lifetime do handle respeitado. A política ensaiada mantém o serviço e recicla bindings; não recria CPUs ou QEMU depois do shutdown terminal. Isso evita confundir sessão de firmware com lifetime dos registries globais, mas ainda precisa de escolha e integração explícitas no backend checked/Core, capacidades publicadas e tratamento das falhas de criação/abertura por fase.

Ainda faltam: adaptador público/serviço, integração causal ao Core, clocks/frequências/IRQ/WFI entre MCUs, corpus completo, variantes/ISAs, 1.000 sessões/soak/RSS do produto, comparação de custos com alternativas e distribuição. O fixture não testa `FreeLibrary`, restarts nativos, todos os estados ARM ou fidelidade F411. Não mede ganho de throughput nem resolve a regressão histórica de IRQ a 100 kHz. R00–R10 conservam o escopo original.
