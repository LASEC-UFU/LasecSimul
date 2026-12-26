# Custo dos checkpoints antes da integração de lotes

## Resultado e decisão

O checkpoint atual é caro demais para ser aberto a cada lote curto.
No laço sintético desta campanha, a composição prefixo + Scheduler com
16 unidades por lote teve razão mediana **0,05723** contra a execução
unitária: aproximadamente **17,5 vezes mais lenta**. A captura de estado
foi o maior custo medido, cerca de 245 µs por chamada nos perfis externos.

O perfil interno localizou duas serializações completas: a consulta do
tamanho e a gravação do snapshot custaram aproximadamente **112 µs cada**.
A cópia/captura da RAM de 128 KiB custou aproximadamente **4 µs** nesse
perfil. Portanto, a próxima otimização deve atacar a passagem pelo
formato de snapshot na captura frequente, preservando o formato público,
as validações e a referência diferencial.

Não se habilitaram grants maiores no produto. Reduzir apenas consultas de
contador ou retirar validações não resolve esse custo. A integração de
lotes continua condicionada à reserva de entradas e à aceitação temporal.

## O que foi medido

O cliente próprio executa um pequeno laço Thumb que lê/escreve RAM, sem
MMIO, IRQ, WFI, DMA ou circuito externo. Mapeia 128 KiB de RAM gravável e
flash imutável. Compara seis caminhos:

| Caminho | Operações por lote |
|---|---|
| `single` | chamadas unitárias à CPU |
| `batch` | chamada direta com orçamento maior, sem checkpoint |
| `commit` | checkpoint v1, execução e commit |
| `prefix` | checkpoint v2, execução e commit de prefixo; sem MMIO bloqueado neste fixture |
| `replay` | checkpoint v1, execução, aborto e nova execução do mesmo trabalho |
| `core` | tempo primeiro aceito no Scheduler vazio; reserva, checkpoint v2, execução e promoção no instante aceito |

O caminho `core` mede a infraestrutura
[da etapa anterior](COMMIT_NO_INSTANTE_ACEITO_R10.md) num domínio isolado
construído pelo teste. Ele não prova ausência de entradas num circuito
real nem autorização para adiantar a CPU de produção.

Os objetos reutilizados e as flags são dos clientes de teste do Core
aceitos na etapa anterior. Esta campanha não recompõe o executável
principal nem mede a integração completa do MCU com o circuito.

Cada janela entrega toda a RAM antes e depois, 16 registradores + xPSR,
contadores e os cinco campos do relógio: instante, numerador do período,
denominador, fase e frequência. O runner compara esses valores com a
execução unitária e repete a comparação na publicação. Não basta conferir
somente o contador do laço.

São unidades do orçamento do emulador, não ciclos físicos exatos do M4.
A razão abaixo é tempo da referência unitária dividido pelo tempo do
candidato para o mesmo trabalho. **Não é fator de velocidade do sistema.**

## Janelas pareadas

Foram executadas **560 janelas / 280 pares**, sete pares para cada uma das
40 combinações de caminho e orçamento. Ordem de caminhos embaralhada com
seed fixa e ordem referência/candidato alternada. O compilador principal
foi MSVC, a mesma DLL ARM reconstruída de 205 exports permaneceu intacta.
Todas as compilações terminaram antes das janelas de desempenho.

Para `core`, as medianas foram:

| Unidades por lote | Razão contra unitário | µs por lote | Mínimo–máximo da razão, sete pares |
|---:|---:|---:|---:|
| 1 | 0,00355 | 245,97 | 0,00268–0,00437 |
| 4 | 0,01430 | 246,74 | 0,01122–0,01504 |
| 16 | 0,05723 | 246,89 | 0,05661–0,08999 |
| 64 | 0,22546 | 247,17 | 0,14168–0,36110 |
| 128 | 0,45149 | 248,47 | 0,39976–0,47476 |
| 256 | 0,90196 | 249,13 | 0,78741–0,90750 |
| 512 | 1,79245 | 250,70 | 1,75220–1,85555 |
| 1024 | 3,56783 | 253,53 | 3,48807–3,89376 |

O cruzamento de mediana ocorreu em 512 unidades neste fixture. Isso não
autoriza esses lotes: o firmware/circuito real pode precisar de fronteiras
muito menores. Os números de 1,79 e 3,57 são ganhos locais contra chamadas
unitárias desse laço, sem qualificação de IRQ100k ou dos fatores do produto.

O aquecimento tem 1.024 unidades. Cada caso usa
`min(32768, max(2048, quantum * 512))` unidades medidas, sempre idênticas
nos dois membros do par. Algumas janelas diretas sem checkpoint são
curtas; a dispersão foi preservada. CPU de processo foi registrada, mas
sua contabilização Windows pode ser quantizada em janelas pequenas.
Inicialização, aquecimento, leitura/escrita dos snapshots e fechamento
ficam fora do intervalo de throughput. Afinidade da thread foi restaurada.

## Perfis separados

Depois das janelas, 12 processos instrumentaram os wrappers públicos.
Outros 12 usaram uma DLL privada com somente `arm_instance.c` recompilado,
721 unidades reutilizadas e o restante dos objetos conferidos. Não se
promoveu essa DLL. Foram coletadas **204 amostras nativas**, uma a cada
67 capturas, inclusive aquecimento. Todos os resultados de RAM/CPU/relógio
coincidiram com a referência.

Medianas das três execuções do caminho `core`, em µs por estágio nativo:

| Estágio | µs |
|---|---:|
| consulta do tamanho com serialização | 112,6 |
| alocação do blob | 0,2 |
| gravação com nova serialização | 112,2 |
| decodificação própria do snapshot | 9,7 |
| preflight posterior | 0,6 |
| captura de RAM | 4,1 |
| captura adicional do prefixo | 0,5 |
| reserva do relógio | 0,3 |

Os probes internos delimitam trechos distintos da captura; não cobrem
todo o custo do wrapper. O perfil externo do caminho `core` mediu cerca
de 243 µs para abertura, 1,3 µs para o wrapper de execução, 1,9 µs para
resolução e 2,2 µs para o wrapper de commit do Scheduler. Resolução e
commit são aninhados. Perfis alteram execução e não fornecem fatores de
throughput nem devem ter seus pais/filhos somados.

`checkpoint_begin_common` chama `lq_tcg_arm_save` primeiro com buffer
nulo e depois com buffer alocado. `lq_tcg_arm_save` monta e serializa as
seções antes de testar o buffer. Isso confirma a duplicação observada;
não é uma simples consulta aritmética de tamanho.

Os fontes [arm_checkpoint.inc](../../engine/cpu/tcg/arm_checkpoint.inc) e
[arm_snapshot.c](../../engine/cpu/tcg/arm_snapshot.c) do repositório tiveram
seus hashes comparados aos fontes da DLL reconstruída; coincidiram.

## Cobertura e evidências

- **66 processos funcionais** GCC/MSVC, em 12/16/168 MHz, incluindo
  chamadas unitárias e lotes de 16/1024 unidades.
- **Oito controles do comparador** rejeitaram RAM alterada no fim da
  região, xPSR modificado, denominador de relógio alterado e trabalho
  incompleto, em ambos os compiladores.
- **653 processos** na campanha principal: 66 funcionais, oito controles,
  560 janelas, 12 perfis públicos e sete referências adicionais.
- **12 processos / 204 amostras** no perfil nativo posterior.
- Dois clientes compilados, seis objetos do Core atual reutilizados,
  hashes de fontes/dependências/artefatos conferidos. Nenhuma unidade
  de produto foi alterada ou recompilada no cliente.

Os dois primeiros builds do cliente foram diagnósticos de desenvolvimento;
`build-v3` congelou o cliente medido. A primeira tentativa de instrumentação
nativa recusou uma âncora ambígua antes de compilar; `native-profile-v2`
instrumentou somente a função de abertura. As tentativas foram preservadas.

[Manifesto](execucao/r10-checkpoint-cost/manifesto.json) e
[pacote textual](execucao/r10-checkpoint-cost/evidencia-texto.zip): 1.372
entradas, SHA-256
`8d638fee5d892411c99b7503fe05c4b70d00398aa5e620e0638967cc48a37433`.
O pacote contém referências completas em texto, resultados, comandos,
fontes próprios e os controles. SDKs, DLLs, objetos e logs do monitor do
PC continuam externos.

IRQ100k permanece na medição anterior de aproximadamente 0,28–0,29x.
Reserva/aceitação temporal, melhoria dessa vazão e os demais gates de
hardware, fatores/Livre, FPGA/CLP/áudio/gráficos, soak/RSS e
distribuição/notices/CI seguem abertos. A auditoria integral continua ativa.
