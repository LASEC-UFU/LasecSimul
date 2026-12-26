# Barreira de memória emprestada e DMA real

Esta continuação de R01/R10 liga a proteção das sondagens privadas ao
`CheckedMemoryBus`, ao adaptador STM32 com DMA e ao vínculo do MCU com o Core.
Passaram 148 processos da campanha de acesso/commit/domínio, nove controles
negativos, 182 casos DMA, um mutante do adaptador, quatro CTests e 28 épocas
do editor. A comparação IRQ100k preservou RAM/MMIO e não mostrou perda nas
medianas desta campanha. Não habilita aceitação temporal futura nem satisfaz
o desempenho de tempo real; a meta completa da auditoria permanece aberta.

## Comportamento implementado

`Scheduler::acceptedAccessView()` fornece uma visão fraca, somente de leitura,
da barreira de estado aceito. A reserva fecha essa barreira antes de permitir
alterações privadas de CPU/RAM. Cancelar ou aposentar o ticket não a reabre.
Ela permanece fechada durante toda a restauração, inclusive se uma tentativa
falhar; somente a restauração bem-sucedida ou o commit completo a reabre.
A visão não mantém o Scheduler vivo e recusa acesso depois de sua destruição.
Não toma mutex do Core nem entra no provedor nativo.

Essa visão não é um lease nem torna acessos arbitrários concorrentes seguros.
O barramento conserva a propriedade de uma única thread: acessos estrangeiros
continuam recusados. O proprietário consulta a visão antes de expor ou alterar
memória, sem permitir que outro proprietário inicie uma sondagem entre a
verificação e o acesso.

`CheckedMemorySource` ganhou uma capacidade opcional de instalar um guard
antes do binding. Fontes antigas recusam a capacidade explicitamente, sem
mudar seus métodos existentes. O `CheckedMemoryBus` suportado chama o guard
antes de leituras, escritas e drenagem de invalidações; uma recusa lança uma
exceção, preservando a saída de leitura, a RAM e o log de escritas. Continua
validando alinhamento, permissões, aliases e thread proprietária. Release
descarta o guard, evitando reter o registro de uma sessão anterior.

O DMA STM32 também chama o guard **antes** de iniciar `advanceDma`, para não
descobrir a recusa somente depois de avançar o controlador ou iniciar uma
transferência. Isso protege a entrada dessa operação; não é uma transação
de rollback de todos os outros periféricos.

O runtime do MCU registra um produtor real de memória emprestada quando o
adaptador anuncia acesso à memória. Instala o guard no adaptador antes do
binding: ele invalida o produtor e consulta a barreira, usando somente
metadados. Pode executar sob locks de componente/Core sem esperar nem chamar
a CPU. O produtor permanece **desconhecido**: esta implementação não inventa
uma promessa de estabilidade para DMA, solver ou escritores ainda não
inventariados. Adaptadores sem DMA não recebem esse caminho por instrução.

## Evidência funcional

`test_accepted_commit.py --input-domain --borrowed-access` conserva os testes
anteriores de acesso, preempção, commit e domínio. Acrescenta os casos da
visão fraca, do barramento real e 30 processos nativos GCC/MSVC em 12, 16 e
168 MHz. Cada processo executa 16 instruções privadas e testa recusa de
leitura, escrita, drenagem, início de operação ou primeira restauração.
Confere os 128 KiB completos de RAM, R0–R15, xPSR, ciclos e relógio racional.
Nenhuma leitura expõe a RAM privada; nenhuma escrita recusada a altera. Uma
escrita aceita depois da restauração permanece uma vez nos dois aliases.

Três novos mutantes retiram o fechamento da barreira, antecipam sua reabertura
ou removem os guards do barramento. Todos são detectados, além dos seis
controles anteriores. A v1 chegou aos casos positivos, mas o primeiro novo
mutante provocou exceções durante saída/restauração do próprio teste. A v2
usa falhas de asserção com saída explícita e passou. A v1 permanece preservada
localmente; não foi reclassificada como campanha aprovada.

O Main foi recompilado com 20 tarefas e cache de desenvolvimento. Os novos
testes `scheduler_input_domain` e `scheduler_borrowed_access` integram o CTest
e o grupo hermético. Quatro CTests passaram numa cópia do build, sem alterar
os objetos inventariados do Main. O cliente de editor passou sete positivos,
um negativo e 28 épocas, com históricos iguais em Livre, 1,00x, 1,50x, 2,00x,
2,50x, 3,00x e troca. Main/IPC são reais; a superfície VS Code é simulada.
O Main desta etapa é um build isolado de validação; o bundle local anterior
e as preferências globais não foram promovidos.

O cliente DMA foi recompilado e ligado aos objetos atuais do Main. Repetiu
182 casos históricos: 180 racionais nos fatores/Livre e duas recusas de
relógio legado, com origens 0 e 1.234 ns, packing/FIFO, erros de barramento,
clock e Stop. Os cinco traces de RAM/dados/programas/clocks/IRQ ficaram
iguais à referência. O teste frio do adaptador recusa uma operação privada
antes de avançar o controlador e depois consegue executar a mesma operação
aceita. Um adaptador privado sem esse preflight foi detectado. O mapa de
link impede aceitar um teste que reutilize o adaptador original por engano.
A matriz valida dados e tempo virtual; não mede throughput DMA ou contenção
física de barramento.

## Custo observado em IRQ100k

Foram alternadas 56 janelas, 14 pares por backend, com a mesma DLL ARM v8 nos
dois lados. A referência usa o grafo congelado do Core da receita v8, anterior
às duas integrações de domínio/barreira; o candidato usa o Main atual.
Os artefatos históricos continuam conferidos; divergências entre fontes
históricos e o checkout atual ficam registradas, sem editar recibos antigos.
Não houve compilação ou perfilamento durante as janelas.

| Backend | Razão mediana candidato/referência | Pares mais rápidos | Medianas do candidato por metade |
|---|---:|---:|---:|
| Exclusivo | 1,0030 | 7/14 | 0,3085x / 0,3090x |
| Serviço | 1,0117 | 11/14 | 0,3186x / 0,3181x |

A dispersão dos pares impede tratar esses números como ganho relevante:
razões de 0,8704 a 1,1015 no exclusivo e 0,9101 a 1,2710 no serviço.
As quatro execuções de trace preservaram os 20.006 acessos MMIO e os estados
de RAM completos. Os controles de firmware e de trace também passaram.
Esta campanha não corrige a insuficiência de IRQ100k: aproximadamente
0,31–0,32x ainda está abaixo de 1,00x.

## Pacote e trabalho restante

O pacote em
[`execucao/r10-borrowed-memory/manifesto.json`](execucao/r10-borrowed-memory/manifesto.json)
contém 325 entradas textuais, sem SDK, binários ou logs do PC. O leitor
independente verifica os casos nativos, traces DMA, RAM/MMIO e recalcula as
razões pareadas. Três controles alteram registros e renovam hashes, mas
continuam recusados por inconsistência semântica. Os dois compiladores foram
o limite total: na campanha final, um executou testes e o outro recompilou
Main; depois a medição ocorreu sem compiladores. A coleta do PC foi mantida.

Faltam promessas de estabilidade demonstradas pelos produtores reais de
CPU/IRQ, DMA, memória externa, callbacks do solver e observadores. Os acessos
por ponteiros crus e adaptadores sem a nova capacidade não ficam protegidos
por inferência. Depois dessa cobertura, ainda será necessário implementar
aceitação de intervalos preservando a história causal do Core e medir lotes
maiores no produto. FPGA, CLP, áudio e gráficos mantêm os mesmos requisitos
de tempo virtual/amostras, sem perda ou reescrita de timestamps nas taxas
escolhidas. Continuam pendentes desempenho sustentado, hardware/fidelidade
das sete plataformas, soak/RSS, UI real e fontes/SDK/notices/CI/distribuição.
