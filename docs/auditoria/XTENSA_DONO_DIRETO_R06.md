# Dono direto de execução Xtensa — R06

`xtensa_direct.c` acrescenta execução explícita na thread chamadora para
os grafos LX6/LX7. A composição experimental troca os dois hooks nativos
de criação/kick do RR por `xtensa_direct_rr.c`; não cria thread RR ou fibra
para executar a CPU. O tradutor e executor TCG continuam sendo os nativos.
Esse caminho prepara a integração checked com o Core, cujo MMIO precisa
executar na thread dona do Scheduler. Ainda não publica uma tabela checked.

## Contrato

O chamador habilita o perfil uma vez, antes de `qemu_init`, numa thread já
registrada no RCU nativo. Essa thread constrói e possui até dois núcleos
privados do mesmo perfil/frequência. A criação inicializa flags TCG, contexto
do tradutor, identidade nativa e estado de criação da CPU sem lançar RR.
O perfil é uma composição privada explícita, sem fallback para outra thread.

`direct_call` entra com BQL e TLS da CPU selecionada. Trata trabalho nativo
pendente e pedidos de parada antes/depois do callback; essa fase não executa
firmware. É necessária para commits de memória/TLB que antes eram drenados
pelo laço RR. O callback não pode liberar BQL, executar guest ou conservar
ponteiros emprestados. Reentrância e chamadas de outras threads são recusadas.

`direct_run` possui seu próprio par icount prepare/process, executa fora de
BQL e conserva o limite preparado, contagem e motivos de parada do runner.
Sempre devolve TLS vazio e contadores de preparação consumidos. Trabalho
nativo pendente exige uma chamada de serviço antes de executar. Timers já
vencidos podem ser despachados pela preparação nativa; não existe um laço
RR oculto para executar ou avançar tempo ocioso. Exceções ainda sem resolução
continuam explícitas, sem convertê-las em sucesso.

O notifier de força RCU referencia apenas a CPU ativa, publicada atomicamente.
O fechamento exige os gates fechados/drenados e ambos os espaços retirados.
Marca as CPUs destruídas e remove esse notifier. A barreira de retirada só
é publicada após o callback terminar e o TLS ser limpo. Um join RR continua
obrigatório no perfil RR; no perfil direto `owner_join` retorna `ENOTSUP` e
`owner_joined` permanece falso. A barreira comum `owner_retired` distingue
esses dois protocolos sem fingir um join de thread inexistente.

## Evidência

Passaram 24 processos: LX6/LX7 × núcleo selecionado 0/1 × 12/160/240 MHz ×
chamada pela thread principal/secundária. O segundo núcleo fica residente
em RUNSTALL. Não é execução simultânea de dois firmwares.

Cada processo confere dez orçamentos, de zero a 70.001, com PC e A2 previstos
por instrução tanto em C como em Python. A leitura e escrita MMIO ocorrem
nos contadores locais 201.371 e 201.373, devolvem 41/42 e pedem saída. Os dois
callbacks conferem thread chamadora, CPU TLS e BQL. Também passam saída
pedida por outra thread, acesso direto estrangeiro recusado sem alterar
resultado, breakpoint, passo único, WAITI e IRQ externa até o handler.
O chamador estrangeiro é recusado antes de ler runner/IO; o teste usa também
um ponteiro inválido nesse contexto e confere a preservação do resultado.
LX7 executa uma instrução TIE sobre seu estado extra. Os totais são 201.378
unidades no LX6 e 201.379 no LX7; são unidades icount/instruções, sem
certificação de ciclos físicos.

Os 24 processos comprovam liberação de 48 CPUs/grafos, 96 espaços principal/ER,
48 caches de salto e 24 extensões LX7. Reutilizam os ensaios de leitor RCU
antigo, referências extras, listener estrangeiro e mapas ainda ligados que
impedem retirada antecipada. O recibo direto só aparece após retorno do
callback. Os seis controles negativos detectam contagem, SLEEP e STEP
alterados pelo fixture.

A regressão RR atualizada passa 12 processos e seis controles negativos,
conservando join real e seus oráculos. Os oito casos de ELF direto e os
quatro processos legados também passam; os seis negativos legados são
detectados. São 48 processos normais e 18 negativos nas quatro campanhas,
com os fontes correspondentes congelados. O modo direto compila sete unidades
próprias e quatro composições nativas com `-Werror`, protege os 698 arquivos
de referência e vincula 587 dependências descobertas pelo compilador.

As duas primeiras tentativas foram rejeitadas: faltava drenar commits nativos
antes da configuração e o novo fixture não fechava o gate selecionado antes
da retirada. Corrigiram-se o serviço de fila e o fixture; nenhuma guarda de
liberação foi relaxada. Esses logs são diagnóstico, fora dos casos aceitos.

Evidência: [manifesto e logs de texto](execucao/r06-xtensa-dono-direto/manifesto.json).

## Reprodução e pendências

Etapa posterior: [instâncias e mapas](XTENSA_INSTANCIA_MAPAS_R06.md) já compõem
descritor, dono, memória, controle e retirada de buffers em dois núcleos
executados em sequência. A tabela checked e seu bootstrap no Core ainda faltam.

```powershell
python engine/integration/qemu-static/test_tcg_xtensa_run.py --build build/qemu/windows/out --toolchain <xtensa-bin> --owned-core --retire --direct-owner --output <pasta-nova>
```

O ensaio usa objetos nativos vinculados por hash, em executável privado.
Não reconstrói nem modifica o build aceito e não representa distribuição
reproduzida em checkout limpo. Nenhum binário/ROM ou log privado do computador
é publicado.

Faltam bootstrap/serviço público checked, mapeamento e controle de sessão
pelo Core, timers/avanço ocioso coordenados com Scheduler, ciclo de vida
global/restart/unload, rollback parcial, boot ESP-IDF/ROM/Flash, periféricos
e multicore simultâneo. Os contextos globais TCG/JIT e infraestrutura QEMU
continuam fixados até o fim do processo. Não há medição nova de desempenho:
IRQ100k, capacidade sustentada 1,00x–3,00x/Livre e os demais requisitos da
auditoria integral permanecem abertos.
