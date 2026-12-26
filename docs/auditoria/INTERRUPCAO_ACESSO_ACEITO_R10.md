# Interrupção solicitada por acesso ao estado aceito

## Mudança de produto

Uma chamada bloqueante a `Scheduler::synchronized`, ao encontrar uma
reserva de estado aceito, já cancelava o ticket de polling e aguardava a
restauração. Porém, ela não acionava o callback opcional de interrupção.
Um executor nativo dentro de uma fatia longa poderia continuar executando
até retornar ao polling, enquanto o leitor permanecia bloqueado.

O acesso bloqueante agora captura o callback da mesma reserva, libera
`m_mutex`, solicita a interrupção e volta a aguardar a restauração. O
callback continua sendo chamado no máximo uma vez por fence. Não se busca
um novo callback depois de liberar o mutex. O mecanismo existente mantém
a vida útil da chamada emprestada, e o rollback espera seu término antes
de restaurar CPU/RAM. Exceções do callback continuam registradas no frontier.

`trySynchronized` cancela o ticket e retorna sem executar o callback do
leitor nem aguardar/interromper o executor. Acesso bloqueante pelo próprio
owner durante o probe continua recusado; durante o rollback, o owner pode
usar o acesso protegido para restaurar. O callback de interrupção precisa
continuar usando apenas cancelamento/metadados e não esperar pelo owner.

O teste novo também integra o CTest padrão como
`scheduler_access_interrupt`, no grupo `hermetic`, com timeout de 30 s.

## Verificação

A campanha `test_access_interrupt.py` compilou sequencialmente com GCC e
MSVC, usando a DLL ARM de 205 exports da
[reconstrução integral do checkpoint](REPLAY_CHECKPOINT_PUBLICO_R02.md).

- **20 processos novos:** sete cenários repetidos dez vezes por compilador,
  somando 140 execuções de cenário. Cobrem leitor bloqueante, reentrada em
  operações de fila, falha da interrupção, oito leitores concorrentes,
  consulta não bloqueante, owner e interrupção ainda emprestada ao rollback.
- **10 processos anteriores:** acesso aceito, interrupção, polling,
  frontier e owner residente, em ambos os compiladores.
- **30 processos nativos:** leitor, escritor, consulta não bloqueante,
  falha recuperável de restauração e interrupção, em 12, 16 e 168 MHz,
  nos dois compiladores.
- **Dois controles negativos:** o `Scheduler.cpp` anterior, ligado ao
  teste novo, falhou por não receber a interrupção solicitada pelo leitor.

Além desses 60 processos funcionais, o teste geral `SchedulerTest.cpp`
passou em dois processos, GCC/MSVC, com seus `assert`s ativos.

O main oficial foi recomposto a partir do cache de desenvolvimento com
um compilador, sem declarar build limpo. O teste novo passou também pelo
CTest dessa configuração, com o label `hermetic` e timeout conferidos.
Esse build acrescentou os artefatos do teste sem modificar os artefatos
já registrados do main; os hashes foram conferidos antes e depois.

A regressão no main real passou em **18 processos / 32 épocas**, usando
Uno/ATmega328P e Leonardo/ATmega32U4, firmware Arduino original, fatores
1,00x a 3,00x, Livre e troca de taxa. Os históricos digitais, analógicos,
transições e quantidades de linhas coincidiram integralmente com a
referência anterior. A superfície VS Code desse teste permanece mockada;
isso não certifica interface interativa, throughput ou áudio ao vivo.

Nos seis processos de interrupção nativa, o orçamento era de 64.000.000
ciclos por probe. A chamada foi interrompida entre 675.801 e 5.945.821 ciclos
observados. Esses valores dependem da disputa entre threads e não medem
latência garantida nem ganho de throughput. A restauração e o replay
preservaram toda a RAM de 128 KiB, os 16 registradores conferidos e o relógio
racional; nenhum MMIO do fixture foi despachado durante o probe.

Os relatórios congelam comandos, fontes, dependências, compiladores,
artefatos e hashes. O runner verifica novamente esses hashes ao terminar.
Os binários e SDKs permanecem externos ao pacote textual publicado.

## Limites

Este avanço fecha a lacuna de solicitação de interrupção pelo acesso
bloqueante protegido. Não reserva todos os produtores/aliases de memória,
não aceita tempo futuro e não autoriza pular o solver. A consulta não
bloqueante continua dependendo de quanta finitos e polling do executor.

O benchmark anterior mantém IRQ100k perto de **0,28–0,29x**; não foi repetido
como medição de desempenho desta mudança. Reserva de domínio contínuo,
aceitação atômica e integração de lotes maiores seguem abertas. Também
continuam abertos os demais gates de hardware, fatores/Livre, FPGA/CLP,
áudio, gráficos, soak/RSS, distribuição, notices e CI da auditoria.

A primeira configuração do main nesta campanha foi recusada porque o
teste novo ainda não estava classificado em um grupo do CMake. O registro
foi corrigido; a tentativa recusada foi preservada no diretório privado.

Evidências: [manifesto](execucao/r10-access-interrupt/manifesto.json) e
[textos da campanha](execucao/r10-access-interrupt/evidencia-texto.zip).
O arquivo contém 139 entradas textuais; SHA-256:
`6012188c17fbc4b1cb7d9d082ec5fab8a6ecb01f7b08dbb1ef3e8069285a6772`.
