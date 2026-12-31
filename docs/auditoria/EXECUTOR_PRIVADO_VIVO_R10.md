# CPU/RAM privadas vivas e publicação por journal — R10

## Resultado e decisão

O protótipo agora mantém a CPU e a RAM futuras vivas e separadas da memória aceita
pelo Core. No caminho normal, o commit publica somente as páginas tocadas, sem
copiar toda a RAM, abortar/restaurar a CPU ou repetir instruções. O rollback fica
disponível para descarte/cancelamento. A chamada nativa reúne begin/run/recibo.

A composição final, no circuito fechado de IRQ100k, atingiu **0,332550x** com
razão pareada **1,142436** contra stepping no mesmo Main/provedor: ganho medido
de aproximadamente **14,2%**. Serviço de controle: 0,299647x, razão 0,980256.
**Ainda não atingiu 1x nem 3x. Não foi promovida à produção.**

Esta etapa implementa parte concreta da arquitetura proposta em
[IRQ_RETENCAO_COMBINADA_R10.md](IRQ_RETENCAO_COMBINADA_R10.md). Ela não encerra
a auditoria nem certifica reserva causal geral para circuitos arbitrários.

## Combinações e mudanças em cascata

O usuário reforçou que mudanças podem produzir ganhos multiplicativos em conjunto.
As variantes e seus testes foram preservados. Recusar uma combinação para produção
não significa descartar suas peças ou concluir que não ajudam em outro desenho.

O caminho ensaiado combina:

1. Frame compacto de CPU/MPU/NVIC para recuperação.
2. Journal de primeira escrita canônico por backing, com aliases/helpers.
3. Buffers privados separados dos buffers aceitos, alocados na vinculação.
4. Entrada agregada begin/run/receipt e commit sem replay.
5. Execução de prefixos reais até fronteiras pré-MMIO/sono, com retorno ao Core.
6. Rastreamento persistente de escritas no TLB, sem rearme global a cada bloco.
7. Contador do recibo para contabilização do driver, com diagnóstico independente.

A primeira versão com duas áreas de memória ainda rearmava o journal/TLB em cada
publicação e checkpoint. Uma campanha foi interrompida por recusa intermitente
pré-MMIO; seus logs e medições parciais foram preservados, sem aceite de throughput
completo. O perfil separado orientou o experimento de rastreamento persistente.

O rastreamento persistente conserva a passagem not-dirty enquanto o vínculo
privado estiver ativo. O custo muda de percorrer/rearmar o TLB repetidamente para
acompanhar as escritas. Novos preenchimentos de TLB também recebem a guarda.
O rearme inicial permanece; ao liberar o vínculo, o comportamento usual retorna.
Helpers continuam registrando acessos conservadoramente. O commit limpa o journal
e publica páginas tocadas; não faz flush global ou restauração normal da CPU.

## Comparações medidas

Cada campanha final começou com quatro processos funcionais e terminou 28 janelas
medidas: sete pares por backend, ordem alternada, 100 ms virtuais de aquecimento e
100 ms medidos, 10 mil IRQs por janela, owner no processador lógico 4, modo livre,
sem profiling ou compilação concorrente. O coletor do PC permaneceu ativo.

| Comparação | Candidato exclusivo | Razão pareada exclusiva | Serviço de controle |
|---|---:|---:|---:|
| Conjunto persistente sem contador agregado, antes da correção de refcount | 0,343024x | 1,141068 contra stepping | 0,309384x |
| Com contador agregado e getenv consultado por contabilização | 0,246193x | 0,836886 contra stepping | 0,300772x |
| Mesmo candidato com getenv repetido, contra conjunto sem contador agregado na mesma DLL corrigida | 0,246266x | 0,723226 | 0,301638x |
| Final: opção de diagnóstico armazenada uma vez na vinculação | 0,332550x | 1,142436 contra stepping | 0,299647x |
| Final contra conjunto sem contador agregado, mesma DLL corrigida | 0,335407x | 0,985061 | 0,297934x |

A consulta getenv no caminho frequente era um excesso introduzido pelo próprio
cliente experimental. Passou a ocorrer uma vez na vinculação, preservando o modo
diagnóstico. O ganho total voltou, mas o recibo de contador isoladamente não
demonstrou vantagem adicional: a razão final 0,985 também deve ser lida com o
controle de serviço dessa campanha, razão 0,988772. Não multiplicar razões de
campanhas diferentes nem atribuir todo ganho a uma peça sem comparação adequada.

A medição 0,343024x era funcionalmente válida nas janelas concluídas, mas ainda
tinha a recusa intermitente abaixo. A composição final corrigiu a recusa e foi
medida novamente. Os comandos exatos dos resultados finais estão no pacote.
As referências usam o mesmo grafo Main, incluindo os dois headers pendentes de
memória gerenciada arquivados como inputs; não é benchmark direto do HEAD sem
essas mudanças nem uma atualização automática do provedor distribuído v10.

## Memória aceita e privada

Na vinculação, o cliente cria backings privados a partir da união dos intervalos
host declarados. Sobreposições mantêm o deslocamento dos aliases. O provedor
verifica mapas, permissões, tamanhos, sobreposições e igualdade inicial dos bytes;
recusa qualquer sobreposição entre os dois conjuntos de buffers.

A memória aceita continua sendo a do Core/adaptador. A CPU mapeia somente a
privada. O journal reserva armazenamento uma vez, captura páginas antes de
escritas e publica as páginas tocadas ao aceitar o prefixo. O commit não precisa
invalidar código da memória aceita: ela nunca é o backing executado pelo TCG.
As escritas no código privado continuam passando pela invalidação nativa usual.

No stepping de fallback, a publicação acontece antes de callbacks MMIO e na
conclusão aceita. Instruções só são admitidas depois de sua borda temporal;
uma publicação não adianta o instante aceito do Core. O teste diferencial
confere os snapshots públicos completos, além da RAM aceita.

Durante uma execução futura pendente, operações públicas de CPU recusam antes
de consultar ou mutar esse estado: registradores, snapshot, IRQ, reset e close
não podem atravessar a reserva. Request-exit permanece disponível. O recibo
privado expõe dados somente ao coordenador dono, não aos observadores do Core.
Descarte restaura CPU/RAM privadas, sem sobrescrever RAM aceita.

## Falha intermitente pré-MMIO identificada

O piloto inicial recusou EAGAIN apesar de acceptedOwnPs=188000 ser posterior ao
prazo futuro 187500. Portanto não era erro de arredondamento da borda. O diagnóstico
comparou CPU e NVIC: o primeiro byte diferente estava no offset 24 do NVIC, antes
do vetor de interrupções, cujo offset era 832.

O layout ligado confirmou: offsets 24–27 são Object.ref, o contador de referências
QOM embutido no NVIC. Esse contador pode variar entre chamadas ao runtime, sem
alterar estado arquitetural. A comparação de prefixo foi ajustada somente para
normalizar esses quatro bytes numa cópia, preservando a comparação de todos os
demais bytes. Nenhum campo de interrupção foi excluído ou restaurado para forçar
aceite; a gramática de prefixos seguros permanece a mesma.

O autoteste modifica individualmente os **4.864 bytes** do NVIC em cópias e exige
que somente os quatro bytes de Object.ref sejam tolerados. O estado vivo permanece
intacto. O mutante que aceita todo NVIC falha nesse autoteste antes de executar
código convidado. As recusas anteriores foram preservadas no pacote.

## Validação final

- **48 processos funcionais**, em 12/16/168 MHz, compararam RAM aceita completa,
  17 registradores, contador/clock racional e snapshot público nativo inteiro.
- ALU, FPU, MMIO, sono, código por alias, descarte, versão alterada e request-exit.
  A RAM aceita permanece original durante o futuro; após commit, coincide com
  a privada e com stepping. Cancelamento restaura a origem privada.
- Três controles negativos detectam publicação omitida, acesso público à CPU
  futura liberado e comparação NVIC indevidamente removida.
- **100 inicializações consecutivas** passaram na versão final, com 100 IRQs por
  janela curta e verificações independentes de contador/clock. Não equivalem a
  1.000 ciclos de sessão ou soak/RSS.
- Quatro processos IRQ diagnósticos verificaram cada contador/clock do recibo
  aceito contra consultas separadas, além de RAM/registradores/clock/MMIO.
- Um quarto controle corrompeu apenas o contador agregado: o Core recusou com
  “checked CPU counter diverged”. Só esse cliente foi recompilado, quatro objetos
  foram reutilizados; fontes, flags, includes, objetos e links foram verificados.
- Duas campanhas finais totalizam **56 janelas medidas**: conjunto contra stepping
  e comparação direta com/sem contador agregado. São posteriores aos diagnósticos.

Os quatro provedores finais recompilaram quatro unidades sobre o pai compacto,
reutilizando 718 objetos por variante. Foram preservados 205 exports/ordinais,
imports e recursos; há uma entrada privada ordinal 206. Main/produção não foram
alterados por esta etapa. Apenas o novo cliente de testes nativos foi compilado;
quatro clientes existentes foram reutilizados.

## Limites e próximo trabalho

O piloto está restrito a um circuito estático fechado com um MCU e um adaptador de
timer. O argumento de revisão é metadata de protocolo, não uma lease atômica contra
ponteiros brutos. Alterar RAM aceita sem revogar a reserva e sincronizar a privada
é proibido pelo contrato, mas a API ainda não descobre escritores desconhecidos.

Ainda falta ligar a reserva por participante ao Scheduler e aos acessos reais de
CPU/memória/periféricos/observadores. Entradas antecipadas inesperadas fazem o
piloto falhar, em vez de refazer CPU antiga sobre RAM já modificada. Recuperação
causal, sincronização de escritas DMA aceitas, comandos, depuração, observadores
dinâmicos, reset e coortes precisam de integração e testes próprios.

Próxima sequência: preservar este executor como peça → integrar versões e posse
dos backings reais → recuperar/materializar o prefixo anterior antes de ingressos
antecipados → medir a combinação com o dono de periféricos e reduzir retornos
restantes. Não reaplicar a estratégia de cópia integral/abort em todo bloco normal.
O resultado atual reduz passagens, mas o orçamento de 3,33 µs reais por IRQ a 3x
continua distante.

O contrato global permanece: 1 segundo real = 3 segundos virtuais a 3x,
frequências configuradas preservadas, modos 1/1,5/2/2,5/3/livre para MCU/FPGA/CLP/
áudio/gráficos, sem perda de eventos/amostras ou alteração de timestamps. Sete
plataformas, fidelidade, lifecycle/soak/RSS e SDK/fontes/notices/CI/distribuição
continuam no escopo integral. Meta ativa.

## Evidência e reprodução

[Manifesto](execucao/r10-live-private-planes-v2/manifesto.json) e
[ZIP textual](execucao/r10-live-private-planes-v2/evidencias.zip): **604 entradas**,
SHA-256 `97c9984a1d439be96b5b7ebd6f060abbaab4cb87a87ab77ab3f2b2daa25bd199`.

Incluem fontes próprios exatos, wrappers/clientes, estados, comandos, logs,
diagnósticos e tentativas anteriores relevantes. O corpo externo cputlb.c é
representado por patch e hashes de origem, não por uma cópia do SDK/QEMU completo.
Não incluem DLL/OBJ ou telemetria/logPC.csv. Dependem dos inputs identificados
nos recibos; não são distribuição autossuficiente.

Usar Python sem -O, diretórios novos e recibos íntegros do Main/pai compacto.
Os runners esperam os nomes versionados abaixo:

```powershell
python -B engine/integration/qemu-static/prepare_live_block.py --compact <compact-report> --output <workspace/source-v7> --persistent-tracking
python -B engine/integration/qemu-static/build_private_native.py --native <workspace/source-v7/parent-native.json> --plan <workspace/source-v7/plan.json> --output <workspace/native-v7>
python -B engine/integration/qemu-static/build_current_checkpoint_clients.py --live --core <main-report> --reuse <clientes-anteriores/report.json> --output <workspace/clients-v1>
python -B engine/integration/qemu-static/test_live_final.py --experiment <workspace> --descriptor <descriptor> --output <workspace/campaign-v3>
python -B engine/integration/qemu-static/build_irq_live_experiment.py --core <main-report> --output <workspace/irq-candidate-v5>
python -B engine/integration/qemu-static/test_live_startup.py --build <candidate-report> --native <native-report> --reference <fixture-report> --output <startup-novo> --runs 100
python -B engine/integration/qemu-static/test_irq_live_account.py --build <candidate-report> --baseline <baseline-report> --reference <fixture-report> --provider <provider.dll> --output <diagnostico-novo> --functional-only --verify-receipt
python -B engine/integration/qemu-static/test_irq_live_experiment.py --build <candidate-report> --baseline <baseline-report> --reference <fixture-report> --provider <provider.dll> --output <campanha-nova>
```

O baseline pode ser preparado com --baseline; o pacote conserva o cliente exato
usado. Para a comparação sem contador agregado, usar os fontes de irq-candidate-v3
arquivados: o builder corrente já inclui o contador. Não usar o modo diagnóstico
para afirmar throughput.
