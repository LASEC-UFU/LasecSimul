# Begin, execução e recibo em uma passagem nativa

O protótipo acrescenta uma operação privada sobre o
[frame compacto](FRAME_NATIVO_COMPACTO_R10.md): abrir checkpoint, executar um
grant e ler o estado em uma única chamada ao runtime. Não aceita tempo
futuro, não resolve o checkpoint automaticamente e não foi ligado ao
Scheduler de produção. É uma peça para executar e reter o prefixo uma vez.

## Contrato e implementação

`lq_test_checkpoint_run` valida configuração, tamanho do recibo, orçamento
e modo comum/prefixo. Dentro da mesma chamada dona, usa as operações nativas
existentes de begin/run e consulta estado, 16 GPRs, xPSR e interrupções
pendentes. Os guards de owner/reentrada/contexto continuam ativos. A API
pública v2 e as tabelas de checkpoint existentes permanecem inalteradas.

Retorno negativo significa que begin foi recusado: output preservado e
nenhuma instrução executada. Após begin bem-sucedido, retorna um recibo
mesmo quando run ou sample falham. `opened.token` identifica o escopo vivo,
`run_status` e `sample_status` explicitam a falha, e `stage` informa até
onde avançou. O dono precisa resolver ou restaurar esse escopo antes de
liberar CPU/RAM. Um erro após executar não pode parecer uma recusa sem
efeito, que deixaria um checkpoint órfão.

O código não aplica MMIO especulativo nem muda o instante aceito do Core.
Todos os escritores/observadores e o lifetime do participante ainda precisam
ser reservados por quem chama. A entrada nativa não cria essa reserva.
O prefixo continua com as restrições de certificação anteriores; begin no
modo prefixo não garante que qualquer instrução interrompida seja aceitável.

## Testes e medição

Passaram 30 processos funcionais, em 12, 16 e 168 MHz, mais um controle de
R7 corrompido. Compararam chamada agregada com sequência separada para
commit, abort, begin de prefixo e bloqueio pré-MMIO. RAM integral, 17
registradores, contador lógico e clock coincidiram. Em 64 blocos de aquecimento
por processo, o cliente confere cada recibo contra as consultas públicas
separadas. Os pontos finais também são comparados pelo runner/publicador.

Configuração nula, orçamento zero, prefixo inválido, tamanho incorreto,
output nulo, geração incorreta, memória insuficiente, begin aninhado,
thread estrangeira e reentrada no callback foram recusados. Os casos que
podem consultar estado no dono conferem que RAM/contador/output permanecem
iguais. O teste de thread estrangeira confere a recusa e output, sem fazer
consultas públicas que também exigem o dono.

Duas variantes injetam falhas após begin: uma recusa run antes de executar,
outra sinaliza erro de amostragem após o run. Em três frequências, o recibo
reteve o token, a resolução abort foi possível e os ciclos voltaram a zero.
Isso testa a distinção entre recusa e falha posterior; não é uma campanha
de falhas de hardware/allocators. O mutante de R7 foi detectado pela comparação
do recibo com os getters públicos, sem mudar o estado guest.

No MMIO, o cliente confirma ausência de callback enquanto privado, aborta
e executa normalmente até observar um único callback. EXITs iniciais sem
trabalho continuam sendo tratados dentro do escopo; não viram instruções
ou eventos inventados para satisfazer o teste.

Foram 42 janelas medidas: sete pares alternados para commit, abort e prefixo,
2.048 blocos de até 16 unidades, após 64 blocos de aquecimento, clock racional
de 16 MHz, CPU4 e afinidade restaurada. Nenhuma compilação ou diagnóstico
profundo concorreu com essas janelas. Os dois caminhos usam o mesmo DLL e
o mesmo cliente ligado ao grafo completo do Main.

| Operação | Mediana agregada por bloco | Razão pareada separado/agregado |
|---|---:|---:|
| Begin, run, recibo e commit | 5,32 µs | 1,486 |
| Begin, run, recibo e abort | 16,75 µs | 1,215 |
| Begin de prefixo, run, recibo e commit | 6,57 µs | 1,520 |

A referência desta tabela inclui query de checkpoint e 17 getters para
produzir o mesmo recibo. Não é comparação com o teste anterior que não
exigia todas essas consultas em cada bloco. Os tempos não podem ser
multiplicados pelos ganhos da campanha do frame ou interpretados como
fator IRQ. Abort aqui não inclui replay após a restauração.

## Composição e limites

Cada um dos quatro DLLs experimentais recompilou instance/engine sobre o
frame compacto verificado e reutilizou 720 objetos do pai. Foram preservados
os 205 exports e ordinais originais, imports e recursos PE. A única entrada
adicional é privada, ordinal 206. Não há novo perfil fechado/SDK, rebuild
completo ou promoção do provedor de produção. A composição do pai acumula
as mudanças anteriores de frame/journal; reutilizar 720 não significa que
esses objetos sejam todos idênticos ao v10 original.

O cliente novo foi recompilado e quatro anteriores reutilizados por
flags/closure. O Main continua no grafo reconstruído com dois headers pendentes
de memória gerenciada, arquivados como inputs. Não foram medidas transações
de reserva/aceitação do Scheduler nesta etapa, embora o cliente esteja
ligado ao Main. O coletor do PC permaneceu ativo; dados privados excluídos.

A primeira validação final parou ao comparar exports em ordem ordinal com
a lista retornada em ordem de nomes. A inspeção corrigiu a comparação de
conjuntos ordenados, preservando os ordinais. `--verify-existing` verificou
os 73 comandos/logs/estados já produzidos, sem repetir ou substituir as
janelas medidas. Tentativas de preparação anteriores também ficaram
preservadas no workspace.

## Próximo passo e objetivo aberto

Ligar a operação agregada ao coordenador com reserva específica de CPU/RAM,
janela causal incluindo observadores e handoff do fence entre callbacks.
Reter o prefixo executado até seu rendezvous settled; não repetir o caminho
rejeitado de sondagem/rollback/replay como execução normal. IRQ, DMA ou
observador antecipado precisam cancelar e materializar o estado anterior
ao acesso antes de produzir efeito. O contrato completo segue em
[SONDAGEM_TCG_IRQ_R10.md](SONDAGEM_TCG_IRQ_R10.md).

Ainda faltam a nova coordenação e a medição IRQ100k. A meta de 3x e o
orçamento de 3,33 µs reais por IRQ para o sistema inteiro não foram atingidos.
Velocidades globais/FPGA/CLP/áudio/gráficos, sete plataformas/fidelidade,
lifecycle/soak/RSS e SDK/fontes/notices/CI/distribuição permanecem abertos.
A auditoria integral continua ativa.

## Evidência e reprodução

[Manifesto](execucao/r10-checkpoint-run-v1/manifesto.json) e
[ZIP textual](execucao/r10-checkpoint-run-v1/evidencias.zip): 275 entradas,
SHA-256 `0954c8aa073dd6b93eccea38c68f0865b259bb70f33cd18f1043ee48a4a3975d`.
Publicador verifica hashes, estados/RAM, superfície PE e recalcula medianas.
Inclui fontes próprios exatos, receitas, logs e RAM hexadecimal. Exclui
DLL/OBJ/SDK e telemetria; depende dos inputs externos identificados nos recibos.

```powershell
python -B engine/integration/qemu-static/build_checkpoint_run_receipt.py --compact <compact-report> --output <workspace/native-v2>
python -B engine/integration/qemu-static/build_checkpoint_run_receipt.py --compact <compact-report> --output <workspace/native-corrupt-v2> --corrupt-register
python -B engine/integration/qemu-static/build_checkpoint_run_receipt.py --compact <compact-report> --output <workspace/native-run-failure-v1> --fault run
python -B engine/integration/qemu-static/build_checkpoint_run_receipt.py --compact <compact-report> --output <workspace/native-sample-failure-v1> --fault sample
python -B engine/integration/qemu-static/build_current_checkpoint_clients.py --core <main-report> --reuse <clients-report> --output <workspace/clients-v3> --aggregate
python -B engine/integration/qemu-static/test_checkpoint_run_receipt.py --experiment <workspace> --descriptor <descriptor> --output <workspace/campaign-v1>
python -B engine/integration/qemu-static/publish_checkpoint_run_receipt.py --experiment <workspace> --output <publicacao-nova>
```

Usar diretórios novos e Python sem `-O`. O runner espera os nomes acima;
`--functional-only` omite medições. `--verify-existing` só verifica os outputs
já existentes contra a sequência esperada e seus hashes de logs, sem executar
de novo as janelas. O publicador conserva hashes originais; ferramentas atuais
podem ter evoluído desde uma tentativa inicial.
