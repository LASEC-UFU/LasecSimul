# Reutilização da posição contabilizada — R10

Em 25/12/2026, uma candidata privada reutilizou o resultado de `edgeNs(0)`
dentro de `CheckedCpuScheduler::account()`. A função de referência contém
sete pontos dessa consulta, alguns condicionais. A candidata calcula a
posição uma vez após avançar o relógio e novamente se o serviço adotar a
posição de outro core. Preserva validação inicial, consultas de ciclos,
geração/binding, comparação de relógios, progresso e commits. Não amplia
grants, altera clocks ou remove verificações do provedor.

**A candidata não foi incorporada ao produto:** a medição não mostrou
ganho consistente entre os dois caminhos e os dois blocos da campanha.

## Resultado funcional e medição

| Caminho | Mediana referência | Mediana candidata | Mediana das razões pareadas | Pares favoráveis |
|---|---:|---:|---:|---:|
| Exclusivo | 0,289015x | 0,291629x | 1,017044 (+1,70%) | 9/14 |
| Serviço de um core | 0,291596x | 0,290244x | 0,995254 (−0,47%) | 5/14 |

As razões individuais variaram de 0,812836 a 1,284419 no exclusivo e de
0,961572 a 1,147851 no serviço. No primeiro/segundo bloco de sete pares,
as medianas referência → candidata foram 0,288127x → 0,312670x e
0,289902x → 0,287901x no exclusivo; no serviço, 0,288968x → 0,291641x e
0,292749x → 0,289011x. Todos os pares foram mantidos. Frequência efetiva,
temperatura e carga concorrente do host não foram isoladas; não se atribui
essa dispersão à mudança de código.

Foram 56 janelas sem instrumentação, 14 pares por backend, com ordem
alternada. Cada processo aqueceu 100 ms virtuais e mediu outros 100 ms,
confirmando 10.000 IRQs na janela, 16 MHz nominal, IRQ100k, Livre, owner
na CPU lógica 4 e afinidade restaurada. O plano de energia ficou igual.
Todas as compilações terminaram antes das medições, com uma tarefa por vez.

Antes das janelas, quatro processos separados com instrumentação
confirmaram igualdade integral das 20.006 escritas MMIO Core, incluindo
timestamps/ordem, e da RAM em 100 e 200 ms entre referência/candidata e
exclusivo/serviço. O oráculo do firmware e os sete controles de corrupção
do comparador passaram. Outros quatro processos rejeitaram o firmware com
contador incorreto. O fixture não lê MMIO nem cobre todos os acessos internos
do provedor ou o trace completo de entrega de IRQ.

## Construção e evidência

O runner `experiment_account_edge.py` compila os dois fontes Scheduler,
um único cliente e a instrumentação MMIO com MSVC/O2. Reutiliza os mesmos
80 objetos comuns, biblioteca host e DLL ARM de produto
`6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb`.
Os executáveis sem/com trace são distintos. As dependências efetivamente
incluídas e as entradas/artefatos ficam vinculados por hashes antes/depois.
Não houve rebuild nativo, rebuild limpo de distribuição ou validação GCC
desta candidata. Nenhum fonte ou artefato aceito foi sobrescrito.

[Manifesto](execucao/r10-account-edge/manifesto.json) e
[pacote textual](execucao/r10-account-edge/evidencia-texto.zip): 89 entradas,
incluindo fontes próprios, candidata, logs, estados e resultados completos.
Não incluem binários, corpos de terceiros ou logs privados do PC.

O resultado limita esta tentativa local: reduzir consultas repetidas de
posição não demonstrou a correção de IRQ100k. Os perfis anteriores continuam
apontando custo dominante no caminho run e no trabalho nativo incluído nele;
suas estimativas não são uma decomposição exata. A causa histórica de
1,714x e o aceite integral da auditoria continuam abertos.

```text
python engine/integration/qemu-static/experiment_account_edge.py --baseline <benchmark-pump-servico> --trace <campanha-mmio-aceita> --output <pasta-nova> --evidence-output <evidencia-nova>
```
