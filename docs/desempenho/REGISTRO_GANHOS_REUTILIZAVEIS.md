# Registro de ganhos reutilizáveis de desempenho

## Orientação permanente do projeto

Por solicitação do usuário em 01/01/2027, **desempenho é prioridade transversal
do LasecSimul**. Uma melhoria encontrada em uma funcionalidade deve ser
extrapolada e aplicada às outras funcionalidades em que suas condições sejam
válidas e o ganho seja verificado. Isso inclui Core, LQEMU/MCUs, FPGA, CLP,
solver, periféricos, IPC, gráficos, áudio e interface.

Este registro deve ser consultado antes de novos estudos de ganho. Registrar
também tentativas sem vantagem, regressões e limites: evitar repetir trabalho
e evitar transferir um atalho que só funciona num fixture para o produto.
Não considerar uma técnica concluída globalmente porque passou em um chip.

## Catálogo atual

Os fatores abaixo são de experimentos identificados, não promessa de ganho
para outro subsistema ou para o produto completo.

| ID | Técnica e evidência | Onde reaproveitar | Condição de aplicação / estado |
|---|---|---|---|
| G01 | CPU e periféricos no mesmo domínio temporal; [prova real timer/RCC](../auditoria/DOMINIO_CPU_TIMER_R10.md) e [MMIO no domínio](../auditoria/MMIO_DOMINIO_R10.md): último piloto 1,69x, razão 5,10 sobre o Core do fixture | Outros grupos MCU/periféricos; ilhas FPGA; execução CLP; processadores de sinais | Experimental. Só agrupar participantes possuídos e parar antes de consumidores externos. Produto ainda precisa reserva, snapshots/rollback e publicação correta |
| G02 | Deadlines absolutos reutilizados enquanto o modelo não muda; [mesmo executável/provedor](../auditoria/DOMINIO_CPU_TIMER_R10.md): razão 1,082686, varreduras 180.018 → 40.006 em 200 ms virtuais | Timers, PWM, USART/DMA, blocos temporizados FPGA/CLP, agendamento de amostras | Experimental. Invalidar em toda mutação, inclusive leitura com efeito, wakeup e clock. Não supor estabilidade de estado compartilhado |
| G03 | Execução até a fronteira, em vez de retornar por instrução; [campanha combinada](../auditoria/MMIO_DOMINIO_R10.md): razão 2,641775 entre blocos e unidade no mesmo domínio | Backends de CPU, máquinas de estados, interpretadores CLP, kernels digitais | Experimental. Conservar eventos empatados, contadores, exceções e limites de observação; não pular instruções ou eventos |
| G04 | Terminar acesso possuído no dono, aplicar IRQ e retrair a concessão; [comparação direta](../auditoria/MMIO_DOMINIO_R10.md): +19,06%, run 20.000 → 10.000 por 100 ms virtuais | Interfaces internas entre processador e dispositivos possuídos; grupos de co-simulação | API privada 209 M-profile. Exige fase válida/BQL/topologia, propriedade provada pelo caller e limite menor após novo prazo. Não autoriza reentrada pública |
| G05 | Agregar estado/recibos para remover consultas repetidas; [resultado](../auditoria/ESTADO_ACEITO_IRQ_R10.md) sem vantagem robusta isolada | IPC, interfaces de backends, modelos que consultam vários campos do mesmo estado | Não ativar pelo número de chamadas removidas. Capturar todos os campos após toda operação pode consumir a economia. Usar invalidação/versão e medir a combinação |
| G06 | Amortizar a abertura de checkpoints por trabalho útil; [mínimo quatro](../auditoria/BLOCOS_AMORTIZADOS_IRQ_R10.md): 40.000 → 19.999 blocos, razão 1,161691 sobre blocos curtos | Especulação, transações, batching, snapshots de máquinas virtuais | Limiar é da carga ensaiada, não regra universal. Manter fallback e não tornar guardas mais fracas para abrir blocos maiores |
| G07 | Publicar RAM esparsa e conservar CPU privada, evitando replay no commit; [runtime vivo](../auditoria/RUNTIME_GERENCIADO_VIVO_R10.md) | Memória compartilhada, DMA, buffers de sinais, co-simulação | Parcial/experimental. Aliases, revisões, observações e recuperação antes da mutação precisam participar do contrato |
| G08 | Consultas de horizonte sem refazer a fila: três heaps indexados e snapshots atômicos já existem em [EventQueue](../../core/src/simulation/EventQueue.hpp) e [Scheduler](../../core/src/simulation/Scheduler.hpp) | Já comum a todos os participantes que usam o Scheduler | Implementado anteriormente. Consultas são de topo/atômicas; não criar outro cache por assumir que ainda há varredura ou lock em cada consulta |
| G09 | Reusar tradução/TBs e contexto imutável validado; [auditoria](../auditoria/AUDITORIA_ARQUITETURAL_LQEMU.md), [fronteira IRQ](../auditoria/BLOCOS_AMORTIZADOS_IRQ_R10.md) | Outros backends e processamento compilado | Preservar invalidação, SMC, mapa/ISA e ciclo de vida. Não atribuir ganho ao tamanho do código ou à remoção de uma biblioteca sem medição |
| G10 | Manter diagnóstico separado do throughput, comparar estado completo e usar controles; [perfil nativo](../auditoria/PERFIL_NATIVO_IRQ_R10.md) e [domínio](../auditoria/DOMINIO_CPU_TIMER_R10.md) | Todo estudo deste projeto | Prática reutilizável. Tempos aninhados não são aditivos. Snapshot/trace pode revelar divergência que RAM e registradores não mostram |

## Como aplicar em outra funcionalidade

**G12 — Agrupar tradução/permissões do frame Cortex-M em RAM comprovadamente
contígua.** [Ablação R10](../auditoria/FRAME_IRQ_R10.md): reuso de permissão
sozinho +3,07%, cache físico +2,63%, combinados +10,20% pareado sobre o mesmo
candidato e fator 1,941369x. Experimental, frame básico M-profile v7, não seguro,
MPU desligada. Requer tradução física contígua, RAM direta, checkpoint por
palavra, dirty/TB invalidation e fallback original. Candidatos de outros
backends são apenas hipóteses; o tratamento de exceção em stack não se reaproveita
em FPGA/CLP. MPU/dirty negativos ainda faltam; sem generalização no produto.

**G13 — Agrupar dirty/TB invalidation de stores ordenados num frame contíguo.**
[IRQ R10](../auditoria/INVALIDACAO_FRAME_R10.md): +2,9780% mediano pareado
sobre permissão+tradução, seis pares positivos em sete, mesmo cliente/provedor.
Stores little endian permanecem individuais e ordenados; dirty/TB invalidation
é uma faixa ao final. Experimental. O fixture ainda não cobre SMC com execução
e pilha no mesmo código, fault intermediário, MPU ou retirement. Aplicar a
outros usuários de memória exige prova própria de SMC, dirty, checkpoint e
instantes de observação.

**G14 — Reusar guarda de checkpoint sob exclusão comprovada.**
[IRQ R10](../auditoria/GUARD_CHECKPOINT_FRAME_R10.md): +1,5003% pareado ao
omitir oito consultas repetidas no frame, seis pares positivos em sete.
Experimental e específico ao callback ARM exclusivo. Só é válido se reserva
e exclusão persistirem durante toda a operação, nenhuma entrada pública ocorrer
e checkpoint não puder iniciar no meio. Preservar guards nos caminhos gerais.
Não transportar para memória, DMA, FPGA/CLP ou sessões com checkpoint sem
prova equivalente.

**G11 — Entrar uma vez no dono e reutilizar sincronização sob invalidação.**
[Combinação medida](../auditoria/DONO_PERSISTENTE_R10.md): 1,748643x, razão
pareada 1,026227; entrada isolada sem vantagem consistente. Experimental ARM,
API privada 210. Outros backends e grupos FPGA/CLP são candidatos ao padrão;
a reutilização exige provar que IRQ/consultas não alteram tempo/timers, invalidar
antes de run e após idle, limitar a sequência e interromper na revogação.
Não aplicar o cache a produtores externos ou suprimir sincronizações por
semelhança de nomes. Sem generalização no produto; casos negativos e limites
estão preservados para estudos futuros.

Estudo adicional: [perfil de exceções do domínio](../auditoria/PERFIL_EXCECOES_DOMINIO_R10.md),
29 fases, seis processos equivalentes ao Core. Evidência e plano de combinar
entrada persistente no dono com redução do custo do frame estão registrados.
A primeira técnica pode atender outros backends; o frame depende da ISA e de
provas de permissões/efeitos/falhas. Ambas ainda são hipóteses, sem ganho medido.

1. Identificar o trabalho repetido e o consumidor que realmente exige a
   observação. Conferir a implementação atual antes de assumir custo de lock,
   fila, cópia ou consulta.
2. Relacionar a hipótese a um ID deste catálogo ou criar um novo. Registrar
   participantes, estado possuído, eventos/leituras que invalidam e fallback.
3. Implementar a generalização onde o contrato for válido. Usar implementação
   comum quando isso evitar duplicação; manter tratamento específico por ISA/IP
   quando a correção depender dele.
4. Comparar funcionalmente no escopo real: instantes virtuais, eventos, dados,
   exceções e saída. Incluir um controle que omita a condição essencial e seja
   detectado pelo teste.
5. Medir sem instrumentação, em pares, incluindo combinações/cascatas quando
   fizerem sentido. Registrar latência, throughput, uso de CPU/memória e perdas
   materiais pertinentes. Não multiplicar medianas de campanhas independentes.
6. Aplicar ao produto somente depois dos gates pertinentes; registrar outros
   consumidores aos quais a mesma implementação já foi aplicada e os que ainda
   precisam de adaptação. Ausência de evidência não é aprovação.

## Modelo para novos estudos

Cada entrada deve conter: ID/título; problema; revisão/fontes; técnica comum;
funcionalidades candidatas; invariantes; invalidações; limites de propriedade e
tempo; mudanças em conjunto; referência/candidato; comandos e ambiente; resultado
pareado; controles; memória/latência quando pertinentes; perdas/regressões;
artefatos/hashes; estado de implantação; pendências e próximo experimento.

Usar estados explícitos: **hipótese**, **experimental medido**, **sem vantagem**,
**regressão**, **implementado no produto**, **generalizado e verificado**.
Uma entrada pode ter estados diferentes para consumidores diferentes.

## Contrato global a conservar

Acelerar é processar mais tempo virtual por segundo real, sem alterar as
frequências configuradas: 1 segundo real deve representar 3 segundos virtuais
quando 3x for atingido. Modos 1/1,5/2/2,5/3/livre valem para o sistema inteiro,
incluindo MCU, FPGA e CLP. Gráficos, áudio, amostras e eventos conservam seus
instantes virtuais; reduzir repinturas da interface não autoriza perder dados
de simulação. Distinguir fator pedido de fator efetivo e respeitar capacidade
do host e backpressure.

O roteiro de execução atual permanece em
[EXECUCAO_ROADMAP.md](../auditoria/EXECUCAO_ROADMAP.md). Este catálogo acrescenta
a política de reaproveitamento e rastreabilidade; não encerra a auditoria nem
redefine seus gates de suporte, fidelidade, ciclo de vida e distribuição.
