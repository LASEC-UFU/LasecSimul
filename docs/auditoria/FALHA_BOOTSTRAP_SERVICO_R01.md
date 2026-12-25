# Fechamento após falha nativa no serviço M4

Continuação posterior: [bootstrap de dois cores M4](FALHA_BOOTSTRAP_DUPLO_R01.md),
com falhas nos dois slots, retirada de peers e campanha própria. Os limites
abaixo conservam o escopo e a época desta campanha de uma instância.

Continuação da [recuperação do host](RECUPERACAO_HOST_SERVICO_R01.md).
Esta etapa conecta ao serviço o protocolo de retirada já existente para
uma instância M4 parcialmente criada. A auditoria integral permanece aberta.

## Mudança funcional

Antes, o serviço guardava o erro de realização e seu `close` retornava
`-ENOTSUP`, mesmo quando o grafo correspondia a uma das formas que o
protocolo de instância já sabia retirar. A preparação parcial não conduzia
ao fechamento do serviço. As quatro observações com a implementação
anterior confirmaram handle retido e recusa nos relógios legacy/rational,
após falha de SysTick e após o handler de realização da CPU.

O serviço agora registra quando a forma falha foi preparada para cleanup.
Somente o perfil `cortex-m4f` com um core pode habilitar essa recuperação.
Falhas sem CPU/AS usam descarte ou rollback registrado, incluindo a espera
fora do BQL por callbacks de RCU. Falhas com CPU/AS passam pela preparação
do grafo, estacionamento do owner, fechamento da instância e retirada de
AS/CPU/grafo, antes do shutdown de I/O/RCU/TCG já existente.

O start continua retornando o erro original e não publica o serviço como
ready. O owner nativo é conduzido para sua fronteira de fechamento sem
anexar a instância falha como uma sessão utilizável. Quando nenhuma CPU
foi criada, não se inventa uma execução de fibra: usa-se o protocolo de
cleanup vazio do runtime. `close` permanece retomável e conserva o handle
enquanto referências ou callbacks impedem a liberação.

Uma forma de falha que não passa pelas guardas continua retida/recusada.
O novo caminho não autoriza o mesmo procedimento para M3 ou para um
bootstrap de dois cores. Seus grafos, peers, recursos RR compartilhados e
rollback por fase ainda exigem implementação e provas próprias.

## Campanha nativa

`test_native_service_failure.py` produziu três DLLs privadas em saídas
novas: referência com sonda, candidata com sonda e candidata de produto
sem sonda. Cada composição recompilou uma unidade (`arm_runtime.c`, que
inclui `arm_service.inc`) e reutilizou 721 objetos protegidos. Não é uma
reconstrução nativa limpa. Os 2.099 fontes da candidata de produto diferem
da referência somente em `project/engine/cpu/tcg/arm_service.inc`.

Os hooks de falha são derivados do fixture próprio de rollback da
instância e ficam exclusivamente nas DLLs de diagnóstico. São onze pontos:

| Ponto | Falha injetada |
|---|---|
| 1 | antes da realização ARMv7M |
| 2 | seleção de modelo de CPU inexistente |
| 3 | propriedade da CPU antes de sua realização |
| 4 | configuração MPU inválida após registro, antes de AS/vCPU |
| 5 | realização de NVIC recusada |
| 6–7 | antes/depois do handler de realização de SysTick |
| 8–9 | antes/depois do handler de realização de DWT |
| 10 | depois do handler ARMv7M, antes de marcar sucesso qdev |
| 11 | depois do handler da CPU com AS/vCPU, antes do sucesso qdev |

Passaram 50 fechamentos: 11 pontos × dois relógios × chamador inicialmente
thread/fibra (44), mais seis casos com referência externa ao grafo nos
pontos 6/9/11. A referência retida impede a conclusão até ser devolvida;
o teste exige que o handle continue vivo nesse intervalo. Depois do close,
exige handle nulo, ausência de CPUs e de serviço ativo, estado de fibra
restaurado e runtime terminal. Também verifica bind recusado após start
falho, output preservado e recusa de abrir outro runtime no processo.
Não faz free forçado de um handle recusado na referência.

A guarda explícita do modelo M4 foi acrescentada antes da consolidação,
e a campanha completa foi repetida em novas saídas. A candidata de produto
final tem SHA256
`d83fda3317f1ef69b756b953189bc4649fcbec426570bfd10b39b0b54d852b25`.
Os artefatos da rodada intermediária continuam preservados; não contam
como execuções da rodada final.

## Regressão no Core e rastreabilidade

O runner de recuperação do host passou a fixar a revisão anterior por
argumento (`--previous-revision`, padrão `31fe4f770...`), permitindo repetir
seus controles depois do commit da correção. A referência não depende
mais do HEAD corrente. O runner também recusa uma DLL com hooks de sonda
e acrescenta o cliente real de clock/idle de um core.

Passaram na rodada final 34 fixtures de host, seis detecções de defeitos
anteriores, duas verificações do retry pré-existente, 12 processos de
serviço com dois cores (780 sessões lógicas) e quatro processos de clock
com um core (12 sessões), divididos entre GCC e MSVC. Os clientes reais
foram recompilados; o aplicativo inteiro não foi reconstruído. Coincidiram
os 203 nomes/ordinais de exports, os 22 imports e os metadados VERSIONINFO
e tipos de recurso Windows da DLL de produto e da referência.

A [evidência Core final](execucao/r01-service-failure-core-m4/manifesto.json)
identifica esses 16 processos nativos e as 792 sessões lógicas. O ensaio
intermediário também passou em sua matriz e está em
[manifesto intermediário](execucao/r01-service-failure-core/manifesto.json);
não substitui a repetição com a guarda M4 final.

O [manifesto nativo](execucao/r01-native-service-failure/manifesto.json) e o
[arquivo de texto](execucao/r01-native-service-failure/evidencia-texto.zip)
conservam a campanha de falhas, comandos, logs, mapas, scripts próprios,
identidades das composições e comparação da interface. Os corpos nativos
e do SDK, DLLs/executáveis e logs privados do computador ficam excluídos.

## Limites

Recuperação terminal de um grafo falho não é reinício do runtime. O claim
global permanece fechado depois do shutdown, e unload não foi aprovado.
Continuam abertos: falhas de dois cores/M3/Xtensa e demais formas não
validadas, criação de novo runtime no mesmo processo, retirada de todos
os roots globais, soak/RSS de firmware ativo, distribuição/geradores/CI,
demais plataformas e fatores globais de tempo. Não houve benchmark novo
da regressão IRQ100k, causalidade de 1,71x ou ganho de velocidade/RSS.
