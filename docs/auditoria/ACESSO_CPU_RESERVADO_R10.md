# Acesso à CPU durante uma reserva privada

A continuação de R01/R10 liga a CPU real ao domínio declarado de entradas.
Os construtores exclusivo e de serviço de `CheckedCpuScheduler` instalam a
barreira antes de iniciar `CheckedCpuSession`. A declaração `NativeCpu` começa
desconhecida e não publica um intervalo de estabilidade. Isso impede tratar
a presença do produtor como prova de ausência de entradas futuras.

Uma referência previamente obtida por `session()` continua sujeita à barreira.
Leituras de registradores, ciclos, clock, debug, snapshot e protocolos de
execução verificam a disponibilidade antes de chamar o Native ou escrever
nas saídas. IRQ, frequência, reset, mapeamentos, debug com escrita,
breakpoint, watchpoint, invalidação e load revogam a declaração antes de
uma alteração aceita. Durante a reserva, essas alterações externas recusam
o acesso; não são silenciosamente adiadas nem aplicadas à CPU privada.

## Autorização e restauração

`speculationAccessPermit(token)` exige o dono de uma reserva com ticket ainda
válido. A autorização é passada explicitamente a cada chamada privada de
execução, leitura ou checkpoint. Não há privilégio implícito de thread ou
escopo que um callback possa herdar. Outra thread, outro Scheduler, uma
autorização padrão ou uma autorização de reserva anterior não passam.

A autorização delimita acesso; não substitui o checkpoint nativo, o limite
do quantum nem a consulta ao ticket antes/depois da execução. Um executor
deve parar e restaurar ao observar cancelamento. A autorização que permanece
válida para restauração não certifica um novo intervalo de execução causal.

Cancelar o ticket solicita restauração; não remove a autoridade necessária
para abortar o checkpoint. Uma falha mantém a barreira fechada e permite
repetir a restauração. Commit aceito ou rollback concluído revogam a
autorização antes de liberar observadores. Destruir o Scheduler aposenta a
visão; ela conserva apenas metadados, sem reter Core, modelos ou CPU.
`requestExit` mantém seu protocolo próprio de interrupção e fechamento.

No caminho aceito normal, a visão usa uma leitura atômica, sem adquirir o
mutex do Core ou promover um `weak_ptr` em cada operação da CPU. A revogação
de uma entrada externa usa o mutex próprio do domínio de metadados e não
executa callbacks de modelo ou chamadas nativas.

## Limites confirmados na investigação

O checkpoint ARM impede MMIO privado antes de entregar o callback. O teste
não contorna essa barreira. Outra tentativa usou o snapshot comum e encontrou
`-ENOTSUP` (`-129` neste ambiente). Esse caminho tem precondições distintas,
incluindo origem exata em nanossegundos; o retorno isolado não identifica
qual precondição recusou a operação. Não demonstra que a causa tenha sido
avanço global nativo. A restauração aprovada usa o checkpoint. As campanhas
preliminares ficam preservadas; não são resultados aprovados.

O cenário de reentrada usa um callback MMIO nativo aceito. Dentro dele,
reserva somente metadados de acesso, verifica a recusa da leitura pública
da CPU e desfaz imediatamente a reserva antes de retornar ao Native.
Não avança CPU/RAM privados nesse intervalo e não representa MMIO
especulativo nem restauração através de um avanço global nativo.

## Validação funcional

Passaram 166 processos funcionais GCC/MSVC e 11 controles negativos.
Os 18 processos novos combinam três frequências com os cenários normal,
falha/repetição de restauração e callback. Cada processo compara 128 KiB
de RAM, 17 registradores e os cinco campos do relógio próprio. Os cenários
recusam 32 operações com as saídas preservadas; o cenário de restauração
falha repete as recusas com a barreira ainda fechada. Foram verificadas
também outra thread, autorização vencida e aplicação aceita de registrador.

Os testes do Scheduler cobrem commit, rollback, participante que recusa ou
lança exceção, falha de restauração, destruição e nova reserva. Os controles
novos retiram a barreira da CPU e permitem reutilizar uma autorização
aposentada: ambos são detectados. Permanecem os nove controles anteriores.

O Main oficial foi reconstruído e passou quatro CTests, preservando seus
objetos durante os testes. A reconstrução usa cache de desenvolvimento;
não representa build limpo em CI. O Native permanece na DLL v9 aprovada,
sem alteração de exports, perfil ou corpos C nesta mudança.

As duas disposições do editor passaram sete positivos, um negativo e
28 épocas cada, com históricos iguais em Livre, 1,00x–3,00x e troca.
Main e IPC são reais; a superfície VS Code é simulada. Não houve mudança
de preferência global, e o runtime foi exercitado sem SDK no PATH.
O pacote local atualizado fica em
`build/lqemu-dev/f411-main-v9-cpu-access-3b0eb7fe`.

O replay de DMA passou 182 processos e um controle negativo de preflight,
preservando os históricos anteriores nas duas bases de relógio, fatores e
cenários da matriz. Isso não certifica uma placa completa ou hardware físico.

## Custo observado e evidência

A comparação IRQ100k usou a mesma DLL v9 nos dois lados e os clientes do
grafo anterior e atual do Core. Não houve compilação, perfil ou outra
campanha concorrente durante as 56 janelas pareadas. RAM completa e os
20.006 acessos MMIO permaneceram iguais.

| Caminho | Razão mediana atual/anterior | Pares mais rápidos | Medianas atuais por metade |
|---|---:|---:|---:|
| Exclusivo | 0,99367 | 5/14 | 0,30747x / 0,30687x |
| Serviço | 0,98841 | 3/14 | 0,31433x / 0,31780x |

O custo mediano observado é de 0,63% e 1,16%, respectivamente. Há dispersão
e outliers registrados; esta mudança não demonstra aceleração de IRQ100k.
O ganho entregue é a proteção do acesso real e a declaração da CPU no
domínio causal. O custo atual não fica escondido por resultados sintéticos
de checkpoint de outras campanhas. IRQ100k continua abaixo de tempo real.

O [manifesto textual](execucao/r10-cpu-access/manifesto.json) reúne os
recibos, logs e fontes próprios, sem binários, corpos de SDK ou telemetria
do PC. O leitor independente reconfere recusas, restaurações, matriz DMA,
históricos do editor e estatísticas das janelas arquivadas. Cinco controles
do leitor alteram as alegações e renovam hashes, exigindo recusa sem executar
o Native. O coletor do PC permaneceu ativo.

Leitura reproduzível, somente com a biblioteca padrão do Python:

```powershell
python engine/integration/qemu-static/verify_input_domain_evidence.py docs/auditoria/execucao/r10-cpu-access
```

## Próximos gates

Esta proteção não aceita tempo futuro, não aumenta grants e não converte
placas contínuas em discretas. Continuam necessários os demais produtores
reais, prova do intervalo causal e integração dos lotes. IRQ100k/tempo real,
fatores sustentados de 1,00x a 3,00x e Livre para MCU, FPGA, CLP, áudio e
gráficos, sete plataformas/fidelidade, soak/RSS, UI real e distribuição
permanecem na meta integral da auditoria.
