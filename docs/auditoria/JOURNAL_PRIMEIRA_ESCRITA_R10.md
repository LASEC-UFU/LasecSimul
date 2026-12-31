# Journal de primeira escrita: resultado e limite arquitetural

Continuação da [captura direta](CAPTURA_DIRETA_CHECKPOINT_R10.md) para reduzir
o custo do estado reversível necessário ao [coordenador IRQ 3x](PLANO_IRQ_3X.md).
Esta etapa é um experimento privado. O provedor publicado continua no perfil
v10; não foi criado perfil fechado v11 nem habilitado grant maior no produto.

## Implementação e contrato

O checkpoint reserva antecipadamente espaço suficiente para todo o backup,
mas copia somente os trechos atingidos pela primeira escrita. O hook no
caminho `notdirty_write` do TCG executa antes da escrita. Uma entrada nova
de TLB também é marcada para passar por esse caminho enquanto o checkpoint
está ativo. Nenhum bitmap de migração/VGA/código é limpo ou reservado pelo
journal. O comportamento normal desses clientes continua sendo executado.

As vistas graváveis são ordenadas e reunidas por intervalos de endereços
host, deduplicando aliases sobrepostos. Cada trecho salvo fica dentro da
união dos buffers declarados. O callback salva toda a cobertura da página
TCG atingida antes de permitir que escritas posteriores evitem o hook.
Helpers de exceção passam pela barreira já existente; como ela não distingue
leitura de escrita, o journal salva conservadoramente backing gravável para
ambas. Os hooks não alocam. As operações falíveis terminam antes do rearme.

Abort restaura somente os trechos salvos e invalida o código das vistas de
RAMBlock que os observam, incluindo aliases somente de leitura. A variante
diagnóstica conserva uma cópia completa independente: antes da resolução,
confere os backups salvos e exige que trechos não salvos continuem iguais
ao original; depois do abort, confere a RAM inteira.

As restrições externas da API continuam obrigatórias. Quem chama o checkpoint
deve excluir escritores, leitores, observadores e mudanças de lifetime até
a resolução. O journal não intercepta escrita arbitrária de outra thread no
ponteiro host. Não constitui reserva contínua de FPGA/DMA/solver nem aceite
de tempo futuro do Scheduler. Essa integração continua sendo necessária.

## A regressão encontrada e corrigida no experimento

A primeira versão chamou `tlb_reset_dirty` por intervalo. Essa operação
varreu todos os modos de MMU, incluindo os que não tinham traduções. Apesar
de reduzir a cópia de 128 KiB para 1–3 KiB, o checkpoint pelo Core passou
a cerca de 41,17 µs/bloco, razão pareada referência/candidato de 0,276.
Ou seja: uma regressão, não um ganho. A campanha completa passou 330
processos funcionais, quatro controles negativos e 168 janelas medidas.

Um perfil separado, fora das janelas de throughput, localizou o aumento
na abertura: 22,77 ms acumulados em 512 chamadas do candidato, contra
4,37 ms da referência. Esses valores instrumentados são diagnóstico e não
substituem a comparação sem profiling.

A segunda versão faz um único rearme dentro do dono nativo do TLB e percorre
somente os modos presentes no bitmap `c.dirty`, sob o mesmo lock usado por
fill/flush. Esse bitmap identifica modos com traduções, não páginas de RAM
alteradas. O rearme inclui tabelas diretas e de vítimas. Entradas inválidas,
MMIO e descartes de escrita mantêm os filtros do helper nativo.

## Resultado da versão com rearme limitado

Passaram 348 processos funcionais, os quatro controles negativos e outras
168 janelas pareadas. Clock racional, três frequências funcionais de 12,
16 e 168 MHz; throughput em 16 MHz, CPU4, afinidade restaurada, aquecimento
de 1.024 unidades e janelas de 8.192. Sete pares alternados por operação e
quantum, sem compilar ou fazer profiling durante as medições.

| Operação, quantum 16 | Mediana candidata por bloco | Mediana referência/candidato |
|---|---:|---:|
| Capturar e aceitar | 11,24 µs | 1,086 |
| Truncar prefixo | 11,81 µs | 1,163 |
| Abortar e reexecutar | 26,06 µs | 1,171 |
| Checkpoint pela API do Core | 10,49 µs | 1,086 |

Pela API do Core, quantums 64 e 256 ficaram em 10,59 e 11,79 µs, razões
1,155 e 1,252. Todos os sete pares do Core e do replay, quantum 16, tiveram
razão acima de um. Captura/aceite e prefixo tiveram pares com regressão;
a mediana não apaga esses casos. Não há intervalo de confiança ou ensaio
prolongado que autorize generalizar o ganho. As medianas são das razões
pareadas; não se dividem medianas de campanhas diferentes.

Esses custos são de loops isolados com RAM mapeada, não de IRQ100k.
O replay de 26,06 µs desta campanha não pode ser comparado diretamente com
os 24,94 µs de outra campanha para inferir regressão: a referência de cada
par mudou de custo entre as execuções. O ganho declarado é somente contra
o v10 executado no respectivo par, no mesmo grafo do Main.

## Cobertura e controles

Além dos casos anteriores de API, prefixo, exceções, SysTick e código
automodificado, o novo cliente cobre:

- RAM já escrita com TLB aquecido e RAM dirty após reset com TLB vazio;
- aliases parcialmente sobrepostos e escritas cruzando páginas;
- endereço host desalinhado com bytes de guarda antes/depois do buffer;
- aliases que fazem colidir entradas e exercitam a tabela de vítimas;
- escrita do helper de empilhamento no trecho final parcial de 513 bytes
  de um buffer de 131.585 bytes, com guardas preservadas;
- 32 ciclos repetidos de resolução por caso, incluindo commits sem trabalho
  e aborts com trabalho, conferindo RAM inteira, 17 registradores e clock.

Nos casos de RAM comuns, o diagnóstico copiou 1 KiB; no cruzamento, 3 KiB;
no alias parcial, 2 KiB. O caso de cauda copiou exatamente 513 bytes, sem
ler o restante de uma página fora do buffer. O espaço máximo de backup
continua reservado; redução de bytes copiados não é redução equivalente
de memória reservada ou RSS.

As quatro versões defeituosas foram detectadas ao omitir, separadamente,
o hook anterior à escrita, a proteção de novos fills, o rearme de entradas
existentes ou a captura de acessos por helpers. Todas falharam por RAM
incorretamente restaurada no cliente. O teste com vítimas é positivo; não
há controle negativo específico que omita somente essa tabela.

Cada variante recompilou três unidades e reutilizou 719 do provedor completo
v10, com closure/hashes conferidos. As seis variantes preservaram os 205
exports, imports e recursos PE da referência. O builder foi corrigido para
resolver nomes relativos de fontes usando o diretório do comando original;
a tentativa inicial falhou nessa seleção e permanece preservada.

Os quatro clientes anteriores foram reutilizados por flags/closure; apenas
o novo cliente foi compilado, um compilador por vez. O Main é o grafo
reconstruído da etapa anterior, incluindo dois headers pendentes de memória
gerenciada, não uma medição do HEAD sem esses inputs. Não houve rebuild
completo de 722 unidades nesta etapa, nem promoção do provedor experimental.

## Decisão

O journal mostrou correção nos casos exercitados e eliminou quase toda a
cópia nesse fixture, mas o ganho final é moderado. Ainda custa cerca de
10,5 µs por bloco no Core, acima dos 3,33 µs por IRQ a 100 kHz e fator 3x,
antes do custo do firmware/periféricos. Não multiplicar esse resultado pelos
ganhos anteriores nem declará-lo como fator de velocidade do sistema.

Preservar o protótipo e reutilizá-lo no coordenador nativo por fronteiras.
O próximo ganho precisa vir também de menos travessias e agendamentos por
instrução, com CPU/RAM privados resolvidos antes de IRQ, DMA ou observador.
Evitar mais um rebuild completo e uma atualização de distribuição isolada
antes de testar essa integração. A última carga IRQ privada medida continua
em cerca de 0,357x; não houve nova medição IRQ nesta etapa.

As velocidades de 1x a 3x e livre continuam globais: três segundos virtuais
por segundo real a 3x, frequências configuradas preservadas, timestamps e
todas as amostras exigidas mantidos. FPGA, CLP, gráficos e áudio fazem parte
do objetivo. Sete plataformas/fidelidade, lifecycle/soak/RSS e fontes/SDK/
notices/CI/distribuição continuam abertos. A auditoria permanece ativa.

## Reprodução

```powershell
python -B engine/integration/qemu-static/prepare_checkpoint_journal.py --native <v10-report> --output <source-novo> --controls --active-tlb
python -B engine/integration/qemu-static/build_private_native.py --native <v10-report> --plan <source-novo/plan.json> --output <native-novo>
python -B engine/integration/qemu-static/build_current_checkpoint_clients.py --core <main-report> --reuse <clients-report> --output <clients-novos> --journal
python -B engine/integration/qemu-static/test_checkpoint_journal.py --clients <clients-novos/report.json> --native <native-novo/report.json> --base <v10-report> --descriptor <descriptor> --output <campanha-nova>
python -B engine/integration/qemu-static/publish_checkpoint_journal.py --experiment <workspace-da-etapa> --output <publicacao-nova>
```

Sem `--active-tlb`, o preparador reproduz a versão inicial lenta. `--smoke-only`
roda os sete casos novos em 16 MHz e os controles; `--functional-only` roda
a campanha funcional completa sem janelas pareadas. Diretórios de saída
devem ser novos. Os recibos preservam os comandos reais e fontes exatos de
cada versão; ferramentas atuais podem ter evoluído desde os primeiros recibos.
O publicador recalcula as medianas e confere estados/RAM/artefatos. Faz a
escrita do ZIP em fluxo para evitar manter os snapshots hexadecimais todos
na RAM do host. O fonte TLB externo fica representado por deltas próprios
e hashes, sem incluir seu corpo completo ou SDK. DLL/OBJ, logs de compilador
e dados do coletor do PC permanecem privados.

[Manifesto](execucao/r10-checkpoint-journal-v2/manifesto.json) e
[pacote textual](execucao/r10-checkpoint-journal-v2/evidencias.zip):
2.556 entradas, ZIP SHA-256
`43bd4140710273658ede583f82398e4e6398928f23e3b3f9226515129525d7ce`.
O primeiro publicador foi interrompido por custo excessivo de comparação
caractere a caractere; seu ZIP incompleto ficou preservado no workspace
temporário. O publicador final compara linhas, usa cache para fontes
idênticos e verifica a reconstrução byte a byte de cada delta. As campanhas
não foram repetidas por essa alteração do empacotamento.
