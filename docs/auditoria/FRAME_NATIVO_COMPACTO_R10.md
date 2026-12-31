# Frame nativo compacto para a execução retida

Esta etapa implementa uma parte necessária do contrato de
[prefixo retido](SONDAGEM_TCG_IRQ_R10.md): capturar e restaurar estado interno
no seu dono, sem reconstruir o plano portátil a cada checkpoint. Continua
experimental e privada. Não habilita execução futura no Scheduler, não altera
o provedor v10 de produção e não representa IRQ100k a 3x.

## Implementação

O novo frame copia `CPUARMState` no dono da instância e mantém uma imagem
tipada do NVIC. Faz cópia própria dos dados das três tabelas MPU, até 16
regiões, e confere identidade de seus ponteiros antes da restauração. Recusa
perfis com ponteiros adicionais de PMSAv8/SAU/GIC, memória de tradução
temporária ativa, cpregs externos ou timers incompatíveis. O contexto continua
restrito a M4F exclusivo, racional, sem SysTick ligado ao Core ou DWT ativo.

O frame tem 13.376 bytes neste build e usa armazenamento TLS do dono nativo.
A certificação de prefixo reutiliza a imagem CPU/NVIC já capturada; não faz
outra alocação/cópia dessas estruturas. O journal continua reservando e
copiando RAM pelos caminhos já testados. Não houve otimização de RSS ou de
todos os buffers do journal nesta etapa.

Abort restaura o estado ARM, dados MPU e campos comuns da CPU; depois aplica
somente os campos mutáveis do NVIC no dono do controlador e recalcula seu
estado derivado. Inclui `lockup`, sem sobrescrever o objeto QOM, MemoryRegion,
wiring ou filas. Mantém rebuild de hflags/flush de TLB e a invalidação seletiva
de código do journal. Request-exit concorrente, icount alto e trabalho bruto
permanecem fora da imagem restaurada. Watchpoint hits transitórios conservam
a política do restorer anterior, sem alterar sua configuração.

É um frame opaco da mesma CPU viva, não um importador de arquivo. O contrato
de lifetime/identidade e os dados alcançados por ponteiros precisam permanecer
válidos até resolver. A admissão desse perfil não é uma prova de compatibilidade
com toda a gramática portátil. O save/load público e seus validadores não
foram modificados. Antes de promover o experimento, o perfil/capacidade deve
ser explicitamente revisto; um layout interno não vira ABI de arquivo.

## Verificação

Passaram 384 processos funcionais, sete controles negativos e 168 janelas
pareadas. A matriz cobre as três frequências de 12, 16 e 168 MHz e conserva
os casos anteriores de API, threads/reentrada/geração, SysTick, prefixos,
helpers, aliases, cruzamento de páginas e restauração de código.

O novo cliente adiciona FPU/FPSCR, máscaras PRIMASK/FAULTMASK/BASEPRI e PSP,
HardFault com handler e lockup. Cada candidato faz 32 aborts por caso,
alternando begin comum e de prefixo, e confere RAM completa, 17 registradores,
contador lógico, clock e todas as seções públicas CPU/controladores após
restaurar. Exercita request-exit antes do último abort. Após os aborts, volta
a executar normalmente e compara com a referência que não fez checkpoints.

Os 36 processos desses novos casos também tiveram as cinco seções públicas
verificadas pelo publicador: CPU comum v1, ARM v22, NVIC v4, SysTick v3 e
DWT v1. A comparação exclui o envelope de 288 bytes com diagnósticos de
trabalho bruto; contador lógico/clock e campos de estado fora das seções
continuam cobertos pelas interfaces e pelo oráculo numérico. Não se exige
retroceder o trabalho já executado.

O payload FPU próprio, de 104 bytes no conjunto de fixtures, foi montado e
ligado com o toolchain ARM. Altera S0, S2, S10, S31, arredondamento/FPSCR e
RAM. O teste exige mudança efetiva da seção VFP após a execução normal.
Os snapshots portáteis são consultados fora do escopo privado; tentar usá-los
dentro dele foi recusado e a tentativa inicial foi preservada. O oráculo
do abort usa as seções depois da restauração, sem relaxar essa restrição.

No diagnóstico nativo, cada abort compara o resultado contra o produtor
numérico anterior, incluindo CPU, MPU, FPU, NVIC, SysTick, DWT e clocks. A
memória é comparada pelos clientes; esta variante não mantém uma segunda
cópia integral da RAM dentro do provedor.

Um teste sintético separado executa a rotina pura de restauração sobre
cópias nativas privadas: 32 estados opacos CPU/MPU, regiões de 8 e 16 entradas,
dados MPU próprios e canários. Confere a recuperação da imagem e das tabelas,
e que o estado vivo permaneceu intacto. Não executa guest, não publica IRQ,
não faz flush de TLB em uma CPU copiada e não manipula ownership QOM.

Os sete controles detectados são as quatro omissões anteriores do journal,
R7 corrompido, FPU não restaurada e cópia MPU ausente. A omissão de FPU é
detectada pelo cliente que compara as seções públicas, com o diagnóstico
numérico desligado nesse mutante. A omissão de MPU é detectada pelo teste
de cópia própria/canários antes da execução. Os mutantes não foram promovidos.

## Desempenho isolado

Sete pares alternados por modo e quantum, CPU4 com afinidade restaurada,
clock racional de 16 MHz, aquecimento de 1.024 e janela de 8.192 unidades.
Sem compilação, profiling ou diagnóstico profundo durante as medições.
Referência: provedor completo v10, usando o mesmo cliente/grafo do Main.

| Operação, quantum 16 | Mediana candidata por bloco | Mediana referência/candidato |
|---|---:|---:|
| Begin, run e commit | 5,03 µs | 2,132 |
| Begin, run e commit de prefixo | 6,14 µs | 2,169 |
| Abort e replay | 20,57 µs | 1,472 |
| Transação pelo Core no instante já aceito | 7,35 µs | 1,964 |

Para quantums 64/256, a transação pelo Core ficou em 7,77/8,68 µs, razões
1,906/2,013. O custo da linha de begin/run/commit inclui a execução do bloco;
não é um cronômetro isolado da captura. As razões são medianas de pares,
não divisão de medianas de campanhas diferentes.

São custos de loop com RAM mapeada, não fatores de velocidade do sistema.
Não multiplicar por ganhos anteriores ou extrapolar para ESP/FPGA/CLP.
O orçamento de 3x a 100 kHz é 3,33 µs reais por IRQ para todo o trabalho:
o resultado ainda excede esse valor e a retenção causal do Core falta.
Não repetir a estratégia rejeitada de sondar/restaurar/reexecutar como
caminho normal. O próximo passo deve combinar frame, receipt agregado e
execução retida, com ingresso antecipado e observadores corretos.

## Composição e limites

Cada variante recompilou duas unidades nativas sobre o journal verificado,
reutilizando 720 objetos desse pai. O journal pai havia alterado três unidades;
uma delas foi substituída novamente, resultando em quatro unidades distintas
alteradas em relação ao v10 completo. Não houve rebuild completo nesta etapa.
Os 205 exports, imports e recursos PE foram preservados nas cinco variantes.

O Main é o grafo reconstruído da etapa anterior e inclui os dois headers
pendentes de memória gerenciada. Cinco clientes foram reutilizados por
flags/closure; só o novo cliente foi recompilado. Houve no máximo dois
compiladores simultâneos na preparação; medições sem compilações. O coletor
do PC permaneceu ativo e seus dados não foram publicados.

O frame por thread não prova unload/restart ou soak/RSS. Serviço/coortes,
outras ISAs e os sete chips não foram certificados por esses testes. Ponteiros
brutos continuam dependendo de exclusão externa. A nova coordenação não pode
expor RAM futura nem omitir hooks/amostras para mostrar velocidade.
IRQ100k 3x, velocidades globais, FPGA/CLP/áudio/gráficos, fidelidade,
lifecycle e fontes/SDK/notices/CI/distribuição permanecem no escopo ativo.

## Evidência e reprodução

[Manifesto](execucao/r10-compact-frame-v1/manifesto.json) e
[ZIP textual](execucao/r10-compact-frame-v1/evidencias.zip): 1.375 entradas,
SHA-256 `03f7e959b44f0b99f9863b2699aa39df2e4836559e12d8fd2e410c651e4f86eb`.
O publicador confere hashes/estado/seções e recalcula as medianas. Publica
texto, receitas, fontes próprios, logs e RAM/seções em hexadecimal, em fluxo;
exclui DLL/OBJ/ELF, SDK, saída de compiladores e telemetria. O ZIP depende dos
recibos/grafo/SDK externos identificados, não substitui distribuição completa.

```powershell
python -B engine/integration/qemu-static/prepare_compact_frame_payload.py --output <payload-novo>
python -B engine/integration/qemu-static/prepare_compact_frame.py --base <v10-report> --journal <journal-report> --output <source-novo>
python -B engine/integration/qemu-static/build_private_native.py --native <source-novo/parent-native.json> --plan <source-novo/plan.json> --output <native-novo>
python -B engine/integration/qemu-static/build_current_checkpoint_clients.py --core <main-report> --reuse <clients-report> --output <clients-novos> --frame
python -B engine/integration/qemu-static/test_compact_frame.py --clients <clients-novos/report.json> --native <native-novo/report.json> --base <v10-report> --descriptor <descriptor> --journal-controls <journal-report> --output <campanha-nova>
python -B engine/integration/qemu-static/publish_compact_frame.py --experiment <workspace-da-etapa> --output <publicacao-nova>
```

Usar diretórios novos e Python sem `-O`. A montagem regenera o header de
fixture no checkout, com recibo de ferramentas e hashes. O publicador espera
a disposição original `source-v4`, `native-v4`, `clients-v3`, `payload-v4`,
`smoke-v4` e `campaign-v1`; os comandos reais estão nos recibos. Tentativas
anteriores foram preservadas, incluindo seleção do wrapper NVIC, ordem de
includes, relocação Thumb e leitura de snapshot dentro do escopo privado.
