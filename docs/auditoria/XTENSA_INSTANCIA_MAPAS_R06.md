# Instâncias e mapas Xtensa — R06

`xtensa_instance.c` compõe o descritor CPU v3, grafo, dono direto, runner,
memória emprestada e retirada. Acrescenta attach, map, run, reset, IRQ,
contadores, registradores GDB, memória de debug e invalidação, com fases
explícitas. Não publica a tabela `tcg-xtensa`: bootstrap e adaptação à API
checked do Core eram pendentes nesta campanha. A etapa posterior
[provedor checked no Core](XTENSA_CHECKED_CORE_R06.md) acrescenta esse
bootstrap num perfil exclusivo de um core/boot por processo.

O construtor copia metadados CPU e callbacks; o teste apaga o buffer do
descritor antes do realize. Instâncias frescas podem ser descartadas;
referência extra impede esse descarte. Uma tentativa nativa parcial fica
retida em FAILED, sem rollback automático ou reutilização silenciosa.
Attach publica o gate somente depois de IO, runner e mapas inicializados.
Chamadas de controle/execução exigem a thread construtora fora do BQL;
apenas request_exit admite outra thread. Reentrância por MMIO é recusada.

## Mapa comum e tradução nativa

`host_map.c` possui wrappers QOM de RAM/MMIO, buffers emprestados, recusa de
sobreposição e recibos de finalização/RCU. É um componente sem tipos ARM ou
Xtensa; o mapa ARM anterior ainda não foi migrado e não foi removido.
Aliases de backing com qualquer permissão de escrita, inclusive entre
instâncias, são recusados até comprovar coerência. Aliases somente leitura
são admitidos; programação pelo debugger invalida TBs também para eles.

A composição de `target/xtensa/helper.c` chama `xtensa_map.c` somente após
tradução nativa bem-sucedida e antes da instalação do TLB. O adaptador
restringe R/W/X nos intervalos físicos registrados, conserva outros bits
nativos — incluindo atributos de cache — e usa as causas nativas
LOAD/STORE/INST_FETCH_PROHIBITED. Não copia o tradutor, o MMU ou o MPU.
Erros nativos seguem seu ramo original. O remapeador global de páginas de
uma placa legada é recusado no attach deste perfil privado.

Mapas menores que a página forçam refill por acesso. O teste aquece o TLB
com uma escrita permitida e depois tenta escrever na região somente leitura
vizinha sem resetar a CPU. O controle que conserva o cache da página inteira
falha na causa esperada, em vez de aceitar a falha genérica de barramento.
Isso protege a fronteira entre permissões distintas numa mesma página.

Debug prevalida o intervalo físico inteiro, não chama MMIO e conserva saída
em recusas. Usa staging para suportar sobreposição com o próprio backing.
Escritas podem programar backing somente leitura e invalidam o código;
essa permissão do debugger não é concedida ao guest. Os registradores usam
o dispatcher GDB nativo e o helper compartilhado existente, preservando PC
ímpar, largura e recusas sem alterar saídas.

## Fechamento e buffers

Close retira publicação, fecha/drena o gate, desanexa mapas com recibo,
processa commits pendentes, quiesce a CPU e retira os espaços principal/ER.
Cada instância pode fechar antes da outra: o teste ainda executa o ELF da
instância restante. A parada terminal do dono só é aceita depois de todas
as instâncias retirarem seus espaços.

Try_dispose exige a barreira do dono e avança por recibos de AS, CPU e mapas.
Leitor RCU antigo impede retirar a CPU; uma referência externa de região
continua retendo os buffers depois da liberação da CPU. O handle só é limpo
depois do último recibo e descarte do grafo. Chamador deve excluir todos os
usuários do handle, inclusive pedidos de saída tardios, antes desse sucesso.
Os buffers e host opaque permanecem vivos em qualquer recusa ou retry.

## Evidência e reprodução

Passaram 24 processos: 16 de ELF e oito sem mapas/firmware. Os quatro planos
do carregador real do Core (LX6/LX7, entrada par/ímpar) são exercitados com
ordem de fechamento 0/1 e chamada pela thread principal/secundária. Em cada
processo ELF, os dois núcleos executam o firmware em sequência, com backings
independentes: são 32 execuções, preservando assinatura, BSS, PC e 15/16
unidades icount até WAITI. Não é execução simultânea ou boot ESP-IDF.

Também passam R/W/X, memória write-only/execute-only, fronteira de subpágina,
falha nativa de barramento não mapeado, MMIO na thread chamadora com contador
local, wakeup por IRQ com EPC/linha preservados, recusa de linha inválida,
recusa de debug sobre MMIO, erro de registrador/largura e alias cujo
imediato compilado passa de 77 para 78 após programação de código. Oito
controles negativos retiram política, refill parcial, invalidação ou recibo
de mapa e precisam falhar na asserção correspondente; timeout não é aceite.

Os 24 processos liberam 48 CPUs/grafos, inclusive nos oito closes sem mapas.
São 13 unidades próprias e seis composições nativas compiladas com `-Werror`,
698 arquivos de referência protegidos e 613 dependências vinculadas.
O GDB system é selecionado explicitamente, sem confundir a variante user.

As regressões com o mesmo harness atualizado passam 24 processos do dono
direto, 12 de retirada RR com join real, oito ELF diretos e quatro legados,
com 18 controles negativos adicionais. O conjunto tem 72 processos normais
e 26 negativos. As fontes de cada composição, dependências e referências
foram conferidas por hash; tentativas rejeitadas não contam como aceite.

Manifestos, comandos e logs de texto:
[execucao/r06-xtensa-instancia-mapas/manifesto.json](execucao/r06-xtensa-instancia-mapas/manifesto.json).

```powershell
python engine/integration/qemu-static/test_tcg_xtensa_run.py --build build/qemu/windows/out --toolchain <xtensa-bin> --owned-core --retire --direct-owner --instance-manifest <cold-aceito>/report.json --output <pasta-nova>
```

O ensaio reutiliza objetos nativos por hash; não modifica referências e não
certifica distribuição a partir de checkout limpo. Binários, ROMs e logs
privados do computador não são publicados.

## Próximos gates

Faltam bootstrap/tabela checked e sessões completas no Core, coordenação de
tempo/timers/idle com Scheduler, snapshot/restore e depuração completos,
rollback parcial, reinício/unload global, boot ROM/Flash/ESP-IDF, periféricos,
coerência de aliases graváveis e multicore simultâneo. Os recursos globais
TCG/JIT/QEMU continuam fixados. Não foi medido ganho de desempenho: IRQ100k,
capacidade sustentada em 1,00x–3,00x/Livre, demais chips e o restante da
auditoria integral continuam abertos. A meta permanece ativa.
