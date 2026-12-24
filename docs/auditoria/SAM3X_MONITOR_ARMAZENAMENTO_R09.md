# Armazenamento temporário do monitor SAM3X — R09

Esta etapa substitui o descarte da observação mais antiga na fila SAM3X do Core por armazenamento temporário em disco. A fila pertence à época ativa e conserva a ordem dos bytes concluídos pelo modelo UART. As sequências, registradores e relógios simulados continuam sendo os do periférico; a gravação não cria um novo relógio de simulação.

## Contrato e implementação

`MonitorByteQueue` usa quatro páginas de 8.192 bytes: cauda, leitura, transferência e recuperação de uma drenagem. O payload fixo é **32.768 bytes por direção**; o objeto medido nos compiladores Windows ocupa 32.960 bytes. Buffers da biblioteca C, caminhos, cache do sistema operacional e o restante do processo ficam fora desse limite. Não se mediu RSS sustentado.

O excedente usa um arquivo temporário privado. Antes de novos spills, um prefixo consumido de pelo menos 1 MiB é compactado quando também representa pelo menos metade da extensão lógica do arquivo. A substituição só é publicada depois da cópia e do flush completos. Isso não constitui um limite universal de espaço em disco: uma fila que continua crescendo precisa de capacidade disponível.

O ganho é retenção além do antigo limite de 8.192 bytes, com recuperação de lotes cuja leitura falhou. O custo é reservar duas filas com 64 KiB de payload fixo por UART e realizar I/O síncrono quando necessário. Flush e compactação podem reduzir a velocidade de parede em tráfego intenso; esta campanha verifica correção, não quantifica esse custo ou demonstra aceleração.

Cada operação UART prepara uma candidata local e reserva o armazenamento necessário antes de publicar registradores, tempo ou bytes concluídos. Falhas de criação, posicionamento, leitura, escrita ou flush são explícitas. Uma escrita parcial pode deixar bytes físicos fora da extensão lógica aceita; a nova tentativa os sobrescreve a partir da posição confirmada. Não se promete retomada transparente do firmware após qualquer falha de armazenamento.

A leitura de uma propriedade do monitor agora abre uma transação no módulo. Uma falha durante leitura ou construção do hex restaura todos os bytes daquele lote, inclusive o prefixo já retirado. O commit ocorre ao concluir a construção da resposta no Core. **Entrega pelo socket, confirmação pelo consumidor e gravação durável permanecem fora desse contrato.** Módulos legados conservam os métodos padrão sem transação; não houve mudança da ABI C dos plugins. O cache do contador de descarte passou a ser atômico para consultas concorrentes.

No Windows, o arquivo usa o diretório temporário UTF-16 do usuário, criação exclusiva e exclusão pelo sistema ao fechar o último handle. A CRT assume o handle por `_open_osfhandle` e o `FILE` assume o descritor; somente o dono corrente fecha o recurso. A escolha evita o comportamento de `tmpfile_s` de criar na raiz da unidade. Referências: [arquivos temporários Windows](https://learn.microsoft.com/en-us/windows/win32/fileio/creating-and-using-a-temporary-file), [transferência de propriedade do handle](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/open-osfhandle?view=msvc-170) e [tmpfile_s](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/tmpfile-s?view=msvc-170). A alternativa POSIX existe no fonte, mas não foi executada nesta campanha.

## Escopo dos ensaios

O contrato isolado executa GCC e MSVC sequencialmente, com warnings tratados como erros. Cada variante verifica 17 milhões de bytes exatos, I/O curto, falhas injetadas, compactação, rollback e limpeza. O programa roda com TEMP/TMP contendo espaços e `á`. Um subprocesso próprio mantém o arquivo aberto; o runner verifica a presença, termina esse subprocesso e verifica a exclusão pelo Windows. Isso testa limpeza após término de processo, não recuperação após queda de energia.

O perfil SAM3X verifica 65.537 quadros TX e 16.385 quadros RX, retenção desde o primeiro byte, ausência de descarte e rollback da drenagem. A falha de diretório temporário ocorre antes do commit do 8.193º quadro TX; registradores e agenda anteriores devem permanecer iguais, e a nova tentativa deve conservar a sequência inteira. Esses são ensaios do módulo/modelo, sem CPU nativa executando o tráfego longo.

O teste `CheckedMonitorStorageTest` usa `SimulationSession` e propriedades reais com um adaptador de teste. São 25.000 bytes TX e RX; uma leitura falha depois do primeiro bloco e a repetição precisa produzir a sequência completa, sem duplicação. Dois leitores concorrentes consultam o contador. Esse adaptador não representa um chip ou firmware.

O runner integrado recompila o Core e reutiliza os artefatos JavaScript já aceitos, pois esta etapa não modifica TypeScript ou Webview. Reexecuta os 14 cenários de editor nos fatores 1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre, mais troca de fator em execução, todos com idle on/off, além do browser, três regressões legadas e dez clientes nativos. Os clientes UART/ADC precisam conservar exatamente os traces anteriores. A DLL nativa aceita é a mesma; esta mudança não mede ganho de throughput ou correção de IRQ100k.

## Limites remanescentes

- Reinício de época, troca de firmware e destruição descartam a observação da época encerrada. O spool é temporário e não oferece recuperação de crash ou energia.
- O monitor visual continua com limite de apresentação e omissões intencionais durante pausa. ACK, fluxo ponta a ponta, exportação e gravação durável continuam pendentes.
- A adoção atual é SAM3X no Core. Filas legadas de outros adaptadores, FPGA, CLP, gráficos e áudio não recebem automaticamente esta implementação.
- Injeção RX pelo monitor SAM continua recusada. USART/PDC e demais periféricos pendentes não foram implementados aqui.
- Sete plataformas, fidelidade física, ciclo de vida completo, distribuição/CI/licenças, desempenho sustentado e o restante da auditoria permanecem abertos. A meta integral permanece ativa.

## Evidência

Passaram **32 processos e 54 épocas** na campanha completa: quatro testes Core/fila/perfil/monitor legado, 14 cenários do editor/28 épocas, três fluxos legados/seis épocas, dez clientes nativos/20 épocas e um browser. Todos os traces UART/ADC comparados ficaram iguais aos da referência. O monitor legado usou o adaptador ESP32 real com arena sintética, sem executar CPU ESP32. Os dois executáveis isolados GCC/MSVC passaram separadamente, assim como a limpeza normal e após término de subprocesso.

A primeira compilação Core executou 33 passos Ninja. A campanha completa copiou essa fase e precisou somente religar seus sete executáveis, sem alterar o build anterior. Não se repetiu a compilação nativa de 916 unidades: o provedor aceito permaneceu byte idêntico. Compilações limitadas a dois jobs e testes sequenciais; logger privado do PC mantido separado.

Foram preservadas duas fases isoladas não aceitas: GCC não criou temporário de assembler com TMP Unicode; a compilação passou a usar o TEMP comum, mantendo Unicode no runtime. Depois, MSVC `/WX` rejeitou uma asserção constante no teste; ela foi convertida em `static_assert`. Não são falhas ocultadas do runtime. A fase integrada curta aceita também foi arquivada, separada da campanha completa.

Evidências: [manifesto](execucao/r09-sam-monitor-storage/manifesto.json) e [pacote textual](execucao/r09-sam-monitor-storage/evidencia-texto.zip), **2.471 entradas**, SHA-256 `1c558fe320f411bc7d98bb279708a1f5212a67f15e622af11f7e3c2099a5125b`. Contém fontes próprios, comandos, hashes, resultados, estados e mensagens do editor, snapshots anteriores e logs de compilação/teste. Exclui binários, corpos do SDK, imagens e logs privados do PC. O manifesto mantém explicitamente `fullAuditComplete=false`, `fullLosslessEndToEnd=false` e `powerLossDurability=false`.
