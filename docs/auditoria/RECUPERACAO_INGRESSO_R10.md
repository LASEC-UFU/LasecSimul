# Recuperação de prefixo antes de ingressos — R10

## Entrega

O executor privado ganhou operações de recuperação e ingresso versionado.
Um evento que chega depois de o TCG já ter executado o futuro pode cancelar esse
futuro, materializar somente o prefixo anterior ao evento e então aplicar IRQ,
escrita por alias no estilo DMA ou observação no instante aceito do Scheduler.

Passaram **72 processos funcionais e dois controles negativos**, além de **48
processos de regressão da interface viva anterior**. Não houve medição de
throughput nesta etapa nem promoção ao produto. O resultado de aproximadamente
0,333x da [etapa anterior](EXECUTOR_PRIVADO_VIVO_R10.md) não é uma nova medição
desta composição, e a meta IRQ100k de 3x continua aberta.

## Sequência causal implementada

1. A CPU executa um bloco de 64 unidades em RAM privada; a RAM aceita permanece
   anterior. O teste só insere o evento antecipado na fila depois dessa execução.
2. No callback aceito do evento, recover confere token, versão e limites de tempo
   antes de modificar estado. Aborta o checkpoint privado, preservando a memória
   aceita e o trabalho bruto já realizado.
3. Reexecuta em reserva privada somente as unidades cujas conclusões pertencem a
   instantes anteriores ao novo evento. Confere o recibo e aceita esse prefixo.
   A reexecução é recuperação de cancelamento; não volta ao caminho normal.
4. A entrada só é admitida depois dessa materialização. Escrita atualiza o backing
   privado e todos os aliases host aceitos atingidos; IRQ usa a operação interna
   do dono. Cada mutação aceita incrementa a revisão exatamente uma vez.
5. A CPU retoma na próxima conclusão, depois dos inputs e do observador FIFO
   empatados. O evento não é aplicado antes para depois refazer CPU antiga sobre
   RAM modificada.

O limite do prefixo usa a granularidade de publicação do Core. Para um evento
em ns, o último ps permitido é **(ns−1)×1000−origemPs**, e não apenas eventoPs−1.
Toda conclusão que arredonda para o ns do evento deve continuar depois dos
inputs daquele instante. O teste exercita essa diferença em 12/16/168 MHz.

A recuperação com zero unidades apenas restaura a origem. A recuperação positiva
não publica uma instrução incompleta nem executa MMIO convidado retroativamente.
Se o replay encontrar parada inesperada, bloco incompleto ou I/O bloqueado, o
recibo informa prepare_status e eventual token ainda vivo; o chamador deve
resolver/abortar esse token e não admitir a entrada. Esse caminho de erro está
explícito na API, mas sua integração geral e injeção completa de falhas ainda
estão pendentes.

## API e memória

A entrada privada lq_test_live_ingress_api oferece recover, write e irq. A tabela
v1 do executor vivo permanece intacta. O novo export tem ordinal 207, ao lado da
entrada viva 206; os 205 exports/ordinais originais, imports e recursos foram
preservados.

As mutações recusam enquanto houver futuro pendente, quando a revisão não
coincidir ou quando o tempo aceito anteceder o estado próprio atual. Escritas
respeitam a permissão da vista de destino e recusam ROM, MMIO ou intervalos não
cobertos. O tamanho está limitado a 64 KiB por operação neste protótipo. A fonte
é copiada antes do primeiro efeito, permitindo fonte/destino sobrepostos sem
memcpy indefinido; falha de alocação anterior não deixa escrita parcial.

A atualização da RAM privada invalida as traduções de todos os RAMBlocks que
aliam os bytes alterados, incluindo vistas executáveis. Não modifica a frequência
configurada ou inventa ciclos para a chegada da IRQ. O limite de acesso do
controlador real — por exemplo, quais bancos uma DMA STM32 pode alcançar —
continua responsabilidade desse controlador, ainda não integrado nesta rota.

As revisões são metadata de protocolo. Não constituem uma lease atômica contra
escritores brutos desconhecidos, nem uma reserva completa de produtor/observador
do Scheduler. A API exige dono e exclusão dos buffers por seu chamador. A
recuperação não autoriza um chamador a escolher arbitrariamente tempo aceito.

## Testes com o Scheduler real

O cliente está ligado ao grafo completo do Main e usa Scheduler síncrono no dono,
timers settled e eventos hard/quiet reais. O baseline executa uma unidade em cada
conclusão. O candidato adianta 64 unidades, recebe o evento novo e recupera.

A matriz contém três entradas (escrita estilo DMA por alias, IRQ e observação),
quatro posições (logo após a origem, antecipada em uma conclusão, entre conclusões
e empatada com a conclusão 64) e três frequências, em baseline/candidato:
**72 processos**.

Em cada execução, quatro amostras comparam byte a byte RAM aceita completa,
17 registradores, contador, clock racional e snapshot público nativo completo:

- imediatamente antes da mutação, já com o prefixo anterior materializado;
- imediatamente depois da entrada;
- no observador quiet da mesma fila, antes da CPU empatada;
- ao fim de 96 unidades, com IRQ desassertada após o efeito do tratador.

Os traces incluem tags e instantes Core; o publicador também confere a estrutura
binária, tempos das três amostras empatadas e contador final 99, incluindo as
três unidades de preparação. Nenhum acesso MMIO externo é esperado nesse fixture;
o teste recusa qualquer callback MMIO inesperado.

Foram conferidos preservação de outputs em recusas, mutação antes da recuperação,
versão vencida, cutoff inválido, escrita somente leitura e chamada estrangeira.
O mutante sem replay falha na contagem do prefixo antes da entrada; o mutante sem
sincronização aceita falha na igualdade entre backings. Um crash arbitrário não
é aceito como controle negativo.

Na primeira tentativa, o cliente tratava incorretamente a consulta de tamanho do
snapshot como obrigatoriamente ENOSPC, embora a API admita sucesso sem buffer;
a asserção foi corrigida. Depois, a nova rota de IRQ tentou entrar pela função
de instância quando já segurava BQL; passou a chamar a operação interna sob o
mesmo bloqueio. As tentativas sem aceite foram preservadas. O corpus final foi
reexecutado integralmente.

A regressão v1 acrescentou **48 processos** com ALU, FPU, MMIO, sono, código por
alias, descarte, versão e request-exit em três frequências, comparando snapshots
inteiros com stepping. Não é prova de recuperação de todo caso FPU/MPU/exceção:
nessa campanha o replay antecipado usa o loop e o tratador finitos descritos acima.

## Construção e limites restantes

Três variantes recompilaram quatro unidades cada sobre o pai compacto; 718 objetos
por variante foram reutilizados com hashes/closure conferidos. Um cliente novo
foi compilado e cinco foram reutilizados. Um compilador por vez; coletor do PC
preservado, sem publicação de telemetria. Os dois headers pendentes de memória
gerenciada foram arquivados como inputs, não incorporados neste commit.

Ainda falta ligar essas operações aos produtores reais da aplicação: adaptação
STM32/ESP/Due/AVR, controladores DMA, comandos, debug e consumidores. O teste usa
uma escrita no estilo DMA e um circuito fechado; não substitui o corpus do
controlador STM32. Falta a reserva por participante, com revogação antes do acesso,
handoff entre callbacks e recuperação automática antes da primeira mutação real.

Também continuam pendentes falhas recuperáveis completas, cancelamentos durante
I/O nativo, reset, múltiplas entradas/coortes e observadores dinâmicos. O erro não
pode ser transformado em sucesso só porque a CPU chegou a algum estado consistente.
Antes de ampliar o perfil, os novos produtores precisam estar identificados e
suas recusas precisam conservar o estado e o lifetime da reserva.

O próximo passo é integrar o ingresso versionado com os backings gerenciados e o
runtime real, mantendo o caminho por fronteiras, journal persistente e publicação
por deltas em conjunto. Só então medir novamente IRQ100k exclusivo/serviço e os
fatores globais, sem extrapolar o teste funcional para ganho de velocidade.

A meta integral segue ativa: 1 segundo real = 3 segundos virtuais a 3x, frequências
preservadas, modos 1/1,5/2/2,5/3/livre em MCU/FPGA/CLP/áudio/gráficos, eventos e
amostras nos mesmos timestamps virtuais; sete plataformas/fidelidade, lifecycle/
soak/RSS e SDK/fontes/notices/CI/distribuição continuam abertos.

## Evidência e reprodução

[Manifesto](execucao/r10-live-ingress-v1/manifesto.json) e
[ZIP textual](execucao/r10-live-ingress-v1/evidencias.zip): **473 entradas**,
SHA-256 `7946a19598e3120b38870cc25f0e2e9ab25f340a12126396303b55c0ed4cf8a1`.

Conservam helpers/wrappers/clientes próprios exatos, comandos, recibos, snapshots
e RAM em hexadecimal, logs e tentativas anteriores. O corpo externo cputlb.c
aparece como patch sobre origem identificada por hash. Não incluem DLL/OBJ,
SDK/corpos externos completos ou logPC.csv. Dependem dos inputs identificados;
não são pacote autossuficiente de distribuição. O Main continua no mesmo grafo
pendente de memória gerenciada, e não houve alteração do caminho de produção.

Usar Python sem -O e diretórios novos. Os runners esperam as subpastas abaixo:

```powershell
python -B engine/integration/qemu-static/prepare_live_block.py --compact <compact-report> --output <workspace/source-v2> --persistent-tracking --ingress
python -B engine/integration/qemu-static/build_private_native.py --native <workspace/source-v2/parent-native.json> --plan <workspace/source-v2/plan.json> --output <workspace/native-v2>
python -B engine/integration/qemu-static/build_current_checkpoint_clients.py --ingress --core <main-report> --reuse <clientes-anteriores/report.json> --output <workspace/clients-v3>
python -B engine/integration/qemu-static/test_live_ingress.py --experiment <workspace> --descriptor <descriptor> --output <workspace/campaign-v3>
python -B engine/integration/qemu-static/test_live_ingress_regression.py --experiment <workspace> --descriptor <descriptor> --output <workspace/regression-v1>
python -B engine/integration/qemu-static/publish_live_ingress.py --experiment <workspace> --output <publicacao-nova>
```
