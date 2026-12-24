# Retirada dos grafos Xtensa — R06

## Resultado e fronteira

O perfil experimental `LQEMU_XTENSA_RETIRE_EXPERIMENT` acrescenta retirada
dos recursos do [grafo LX6/LX7](GRAFO_XTENSA_R06.md). O modo padrão da
primitiva e o executável de referência permanecem separados desse perfil.
Não é ainda um provedor checked ou um close público do Core.

Passaram 12 processos com retirada: LX6/LX7 × núcleo selecionado 0/1 ×
12/160/240 MHz. Cada processo cria dois núcleos, executa o corpus no
selecionado, encerra a thread RR compartilhada e confirma a liberação de
duas CPUs, dois grafos, quatro espaços de memória e dois caches de saltos.
Os processos S3 também confirmam duas liberações do estado extra TIE.
São 24 CPUs/grafos, 48 espaços e 24 caches nesses 12 processos; não há
execução simultânea do firmware nos dois núcleos.

O corpus conserva os oráculos PC/A2/MMIO, breakpoint/passo, saída por outra
thread, WAITI/IRQ e instrução TIE do estágio anterior. A regressão sem retirada
exercita 12 processos com grafo próprio e quatro com placas legadas. As três
campanhas têm seis controles negativos cada, detectando contagem e motivos
de parada incorretos. As comparações com a regressão conservam os dez
orçamentos e os quatro timestamps MMIO por caso.

Evidência: [manifesto, comandos e logs](execucao/r06-xtensa-retirada/manifesto.json).

## Ordem de encerramento

1. O chamador exclui produtores externos e fecha/drena o gate de saída.
   Na thread dona, com BQL e fora de uma fatia ativa, a retirada remove
   breakpoints/watchpoints e seus aliases arquiteturais, limpa a callback
   de clock, destrói os timers CCOMPARE e bloqueia novas IRQs pelo runner.
   O IO deixa de oferecer a CPU ao chamador.
2. Ainda no owner, a composição nativa remove o listener de memória e
   executa seu último commit enquanto o slot está vivo. Desativa as raízes
   retiradas e destrói os espaços principal e ER. Recibos RCU conservam
   CPU/grafo até a conclusão; mapas e backing do chamador permanecem vivos.
3. Somente depois de ambos os núcleos estarem nessa fase, o owner pede
   parada terminal do RR. O RR conclui seu último process_data, retira o
   timer de kick e o notifier RCU, publica as CPUs paradas e sai da thread.
   O host faz o join real fora do BQL, sem liberar as CPUs antes disso.
4. Depois dos recibos de memória, o host/BQL esvazia TBs e caches de geração,
   retira o estado do detector de loops, chama o unrealize nativo e aguarda
   a liberação diferida dos caches de salto. As CPUs deixam a lista nativa.
5. Sem referências externas ou leitores antigos, libera ER, IRQs, estado TIE
   e objetos de CPU. Separam-se os ponteiros de thread/condição compartilhados
   pelo RR para que os dois finalizadores não liberem a mesma alocação.
6. O chamador retira seus mapas de RAM, aliases e MMIO. Só então o grafo
   vazio, sem referências externas, pode ser descartado e seu slot limpo.

Pedidos fora de fase preservam os objetos. Quiesce/retirada de AS exigem
o owner inclusive nas chamadas idempotentes. Join exige host fora do BQL.
O transporte GDB nativo inicializado é recusado neste perfil, pois possui
aliases e recursos próprios que ainda não foram retirados por este protocolo.
Breakpoints/passo diretamente pelo runner não inicializam esse transporte.

Um listener externo é registrado em cada espaço principal durante o teste.
A retirada o recusa antes de desativar as raízes ou destruir slots; depois
de seu unregister, o mesmo grafo pode prosseguir. Clientes de mapeamento
ou bounce buffers ainda ativos também são recusados pelo preflight; não
se ensaia DMA em operação nesta campanha.

O teste mantém um leitor RCU registrado com os espaços antigos durante todo
o corpus. Após o join, verifica que os recibos ainda não concluíram e que a
liberação antecipada é recusada. O leitor confirma que os espaços continuam
legíveis antes de sair. Depois são conferidas referências extras de CPU e
grafo, que também impedem liberação. Callbacks de free instrumentados no
fixture comprovam as duas liberações de CPU/grafo; a interposição de
qemu_vfree comprova as liberações dos caches e extensões.

## Problemas encontrados e corrigidos

- A revisão nativa enfileira a liberação do cache de salto sem limpar o
  ponteiro emprestado na CPU. O adaptador agora o limpa depois do unrealize,
  conserva o objeto e aguarda o recibo RCU antes de liberar a CPU.
- A tabela global do detector de loops conserva ponteiros para registradores
  e memória. A composição a esvazia depois do join e da invalidação de TBs,
  antes de liberar a CPU. O teste exige pelo menos um estado efetivamente
  alocado e retirado, com `LASECSIMUL_LOOP_SKIP=1` explícito.
- O cache de FlatViews podia manter a raiz ER e sua CPU vivas. Desativar
  raízes definitivamente retiradas invalida esses mapas. Mudanças no peer
  podem enfileirar commits no núcleo ainda vivo; o owner os processa antes
  da fase seguinte.
- A liberação de armazenamento reutilizava o nó RCU já usado pela destruição
  do AddressSpace. O callback de limpeza era substituído. O watchpoint GDB
  mostrou referências remanescentes e ausência da limpeza esperada. A
  composição aplica o helper próprio `cpu-address-space-retire.inc`, já
  usado no ARM: armazenamento recebe um nó separado e posterior ao callback
  nativo. O mesmo vale para ER. O teste conta quatro armazenamentos liberados.
- O fixture inicialmente deixava seu mapa MMIO ligado ao grafo. O descarte
  o recusou corretamente. A correção retira também esse mapa; não relaxa
  a exigência de grafo vazio. A espera de teste usa polling limitado fora do
  BQL, conferindo recibos e referências em vez de impor um drain global.

Tentativas anteriores ficam classificadas como diagnóstico, fora dos números
de aceite. As correções são compostas em fontes/objetos privados; o build
de referência não é sobrescrito.

## Reprodução e composição

```powershell
python engine/integration/qemu-static/test_tcg_xtensa_run.py --build build/qemu/windows/out --toolchain C:/SourceCode/esp-idf-tools/tools/xtensa-esp-elf/esp-14.2.0_20260121/xtensa-esp-elf/bin --owned-core --retire --output <pasta-nova>
```

O script compila sequencialmente seis unidades próprias e recompõe quatro
unidades nativas: physmem, manutenção de TB, detector de loops e RR.
As substituições textuais exigem âncoras únicas e preservam os fontes
originais. A resposta de link troca apenas esses objetos e o main em um
executável privado. Demais objetos nativos são reutilizados por hash.
Os 698 arquivos de referência, fontes próprios/nativos, dependências e
fontes gerados são conferidos antes/depois. Evidência publicada contém
texto/JSON; não contém ROMs, binários nem logs privados do PC.

## Pendências que continuam abertas

O encerramento é **terminal para o owner/runtime nativo**. Criar outra CPU
nesse runtime é recusado: contexto TCG/JIT, classes/globais QEMU e demais
recursos globais não são liberados ou reinicializados aqui. Não se comprova
unload de DLL, novo runtime no mesmo processo ou sessões reutilizáveis.
Os wrappers/backing de RAM do fixture continuam sendo propriedade do
chamador e ficam vivos até o processo terminar.

Também faltam rollback de realize nativo parcial, provider checked/Core,
descritores e loader Xtensa, boot/ROM/ESP-IDF, modelos completos, clocks
independentes, execução simultânea determinística, distribuição limpa e
desempenho sustentado. A retirada é um pré-requisito dessa integração, não
um encerramento da auditoria ou demonstração das velocidades 1x–3x/Livre.
