# Entrada de comandos e aplicação aceita

Esta continuação de R01/R10 integra a fila real da `SimulationSession` ao
domínio declarado de entradas. A categoria `Commands` deixa de ser somente
uma exigência do hook: há um produtor ligado ao armazenamento da fila e aos
caminhos que efetivamente aplicam os comandos.

## Condição publicada

Uma fila vazia, sem aplicação em andamento, é uma condição independente do
relógio virtual. `publishUnchangedSince` permite declarar explicitamente esse
intervalo contínuo. A publicação normal de `InputDomain::Producer::publish`
continua exigindo origem exata: uma promessa antiga comum não ganha validade
em outro instante. Origem futura, intervalo vencido, reset, fonte desconhecida,
categoria ausente e esgotamento continuam recusando uma janela positiva.

A promessa é revogável. Não prevê que nenhum comando chegará: o produtor
invalida antes de inserir um novo comando e cancela o ticket da sondagem.
Publicação e inserção usam o mesmo mutex da fila; não existe uma lacuna
entre constatar que ela está vazia e publicar essa condição. Esse mutex
nunca executa comandos, callbacks do Scheduler ou chamadas nativas.

## Aplicação e caminhos diretos

Uma aplicação rastreada mantém o domínio desconhecido enquanto o lote sai
da fila e seus callbacks rodam. Aplicações aninhadas não publicam antes de
terminar a externa. Se ingressar outro comando durante a aplicação, a fila
permanece desconhecida e pendente. Uma saída por exceção também não publica
uma promessa de conclusão. A reconciliação explícita no início da execução
permite renovar a condição vazia depois de reset.

`SimulationSession::enqueueCommand` também cobre o caminho direto, usado
antes/depois da worker ou pela própria thread do Scheduler. A guarda de
acesso aceito é verificada antes de executar o callback. A drenagem verifica
novamente antes de cada comando. Durante uma reserva privada, ingressar um
comando na fila é permitido; aplicar uma alteração de modelo é recusado.
Após restauração, o comando pode ser aplicado exatamente uma vez.

A aplicação continua sujeita à serialização já exigida pela Session; o
registro não descobre escritores por ponteiros crus, não inspeciona o corpo
de callbacks arbitrários e não substitui o contrato de propriedade dos modelos.
Registro e visão de acesso são ligados ao mesmo Scheduler na integração real.

O caminho comum de fila vazia mantém a leitura atômica anterior em
`drainCommandQueue`: não adquire mutex nem publica a cada instrução/passo.
Aplicações diretas não constroem um deque. A fila não vinculada preserva a
interface `takeAll` dos testes de recursos; a vinculada exige aplicação
rastreada para não expor um lote como se já tivesse sido concluído.

## Evidência funcional

Passaram 186 processos funcionais GCC/MSVC e 15 controles negativos.
Os acréscimos incluem 24 cenários de fila/intervalos, 400 corridas de ingresso
contra commit no instante já aceito e 200 de publicação contra ingresso.
Dezoito processos ARM combinam três frequências com comando enfileirado,
tentativa direta e falha/repetição de restauração. Comparam os 128 KiB de RAM,
17 registradores e os cinco campos do relógio próprio antes da escrita aceita.
A escrita é aplicada uma vez, depois da restauração; o tempo do Core não avança.

Os quatro controles novos retiram a revogação de ingresso, permitem aplicação
privada, publicam durante aplicação ou aceitam uma origem futura de intervalo.
Todos são detectados. A primeira sondagem ARM recusou corretamente o `Settle`
não declarado do teste; a versão aprovada declara seu callback constante.

O Main oficial foi recompilado e passou cinco CTests, incluindo o novo teste
de entradas da fila. Usa cache de desenvolvimento, sem equivaler a build
limpo em CI. Um cliente ligado aos objetos atuais do Main exercita a Session
real: recusa a propriedade privada, preserva seu valor e aceita uma escrita
posterior, além de manter os caminhos em execução, pausa e depois de stop.
Outro objeto `SimulationSession.cpp`, com a guarda direta retirada, substitui
o original no link e faz esse teste falhar. São um processo positivo e um
controle negativo adicionais, sem provedor simulado nesse teste da Session.

As duas disposições do editor passaram sete positivos, um negativo e
28 épocas cada, com históricos iguais em Livre, 1,00x–3,00x e troca.
Main e IPC são reais; a superfície VS Code é simulada. O pacote local
`build/lqemu-dev/f411-main-v9-command-input-21225b57` usa o Main atualizado
e a mesma DLL v9 aprovada, sem alteração dos fontes C ou do perfil Native.
O runtime foi exercitado sem SDK no PATH e sem mudar preferências globais.

O replay de DMA passou 182 processos e um controle negativo, preservando
os históricos anteriores. A primeira execução do novo runner da Session
parou antes de rodar o cliente por tratar `SystemRoot` como chave sensível
a maiúsculas de um dicionário copiado; o runner aprovado usa `os.environ`.
Essa tentativa não é contada como resultado funcional aprovado.

## Medição e pacote textual

A comparação IRQ100k usa a mesma DLL v9 e os grafos do Core atual e do commit
anterior `0519b0255`. As 56 janelas pareadas rodam depois das compilações,
replays e editor, sem perfil ou outra campanha concorrente. Não há alteração
de grants ou habilitação de admissão especulativa. RAM completa e os
20.006 acessos MMIO permanecem iguais.

| Caminho | Razão mediana atual/anterior | Pares mais rápidos | Medianas atuais por metade |
|---|---:|---:|---:|
| Exclusivo | 1,00359 | 10/14 | 0,30192x / 0,30321x |
| Serviço | 0,99832 | 6/14 | 0,31253x / 0,31262x |

Esses resultados não demonstram diferença relevante de vazão. A dispersão
e os outliers ficam preservados; não se usa o par mais favorável como ganho.
O caminho vazio mantém sua forma anterior, mas isso não é uma garantia de
custo zero em toda carga. IRQ100k continua abaixo de tempo real.

O [manifesto e pacote textual](execucao/r10-command-input/manifesto.json)
preservam recibos, logs, fontes próprios e a comparação dos dois grafos.
Não publicam binários, corpos de SDK, configurações ou telemetria do PC.
O leitor independente verifica as recusas, restaurações, corridas, Session
real/objeto alterado, DMA, históricos e estatísticas sem carregar DLL.
Sete controles do leitor renovam hashes depois de alterar as alegações e
precisam ser recusados. Os três pacotes anteriores de domínio, memória e
CPU também foram relidos com sucesso pelo leitor atualizado.
O coletor do PC permaneceu ativo.

```powershell
python engine/integration/qemu-static/verify_input_domain_evidence.py docs/auditoria/execucao/r10-command-input
```

## Gates que permanecem abertos

A condição vazia da fila não prova estabilidade do solver, GPIO/DMA, entradas
elétricas, timers/IRQ, artefatos, FPGA, CLP, Python, áudio ou consumidores de
gráficos. Seus produtores e prazos ainda precisam de provas próprias.
Não há aceitação de tempo futuro, aumento de grants ou conversão de placas
contínuas em discretas nesta mudança. IRQ100k/tempo real, fatores sustentados
1,00x–3,00x/Livre, sete plataformas/fidelidade, soak/RSS, UI real e
fontes/SDK/notices/CI/distribuição continuam na meta integral da auditoria.
