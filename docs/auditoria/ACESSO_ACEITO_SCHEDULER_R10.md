# Acessos sincronizados durante um probe privado — R01/R04/R10 parcial

O Scheduler passa a oferecer `reserveSpeculationAccess(token)`, uma
barreira opcional para **`synchronized` e `trySynchronized`**. Ela fecha
uma lacuna entre executar CPU/RAM privada e permitir que outro consumidor
consulte ou altere o estado protegido pelo mutex do Core. Não é uma reserva
de todos os domínios do simulador nem uma autorização para ampliar grants.

## Contrato

O dono cria o rollback fence, publica um ticket cooperativo e arma a
barreira **antes** de capturar/mutar CPU ou RAM privada. A abertura exige
token vivo, dono correto, ticket não cancelado e nenhuma invalidação já
observada. Reservas duplicadas são recusadas. Um acesso sincronizado
anterior ainda esperando também impede a abertura: renovar o probe não
pode passar à frente desse leitor ou escritor.

Durante a reserva:

- Um acesso estrangeiro que encontra a reserva sob o mutex cancela o ticket por flag atômico e registra
  `SpeculationAccessRequested`. Não chama o provedor nativo pelo produtor.
- `synchronized` espera, liberando o mutex enquanto aguarda. Só executa
  seu callback depois de a restauração terminar e a barreira ser retirada.
- `trySynchronized` retorna ausência de valor, sem executar o callback.
  Se o mutex já estiver ocupado, mantém a recusa imediata anterior, sem
  precisar consultar a reserva.
- O próprio dono não pode abrir um acesso aceito dentro do probe: a forma
  bloqueante lança erro e a tentativa retorna ausência. Isso evita restaurar
  a CPU de dentro de uma chamada nativa ainda ativa.
- Durante o rollback, o restaurador dono pode usar essas operações para
  recuperar seu estado. Os demais consumidores continuam impedidos.

Se a restauração falhar, os bloqueados recebem erro sem executar seus
callbacks; a reserva continua fechada. O mesmo dono pode tentar o rollback
novamente. Somente a restauração bem-sucedida libera acessos. Escritas que
ocorrem depois disso pertencem ao estado aceito e não são apagadas pelo
checkpoint anterior. A fila de eventos continua aceitando entradas: a
barreira não bloqueia o enfileiramento que provocará replay causal.

O chamador precisa manter Scheduler, checkpoint e capturas vivos até o
fim das chamadas. Views de memória não podem escapar do callback protegido.
O ticket precisa ser consultado entre quanta limitados. A barreira não
transforma um run nativo ilimitado em uma operação preemptível.

## Validação

Passaram **166 processos em GCC/MSVC**, incluindo os 138 da campanha
anterior. Os grupos novos são:

| Grupo | Processos | Evidência |
|---|---:|---|
| Unidade de acesso | 2 | dez cenários por compilador: leitor, escritor, tentativa, dono, falha/retry, entrada enfileirada, rollback automático, precondições, callback que lança e renovação |
| CPU nativa | 24 | M4F exclusivo; 12/16/168 MHz × dois compiladores × leitor/escritor/tentativa/falha |
| Mutantes novos | 2 | retirar cada gate dos templates de sincronização foi detectado |

Os quatro mutantes anteriores também continuam detectados. São seis
falhas esperadas dentro dos 166, não processos positivos adicionais.

No cliente nativo, o firmware altera RAM em 1.024 instruções privadas.
Um leitor tenta consultar essa RAM antes do aborto e só observa os bytes
aceitos. O escritor muda uma entrada que o guest consome; a escrita feita
após a restauração sobrevive e participa do replay. A referência é uma
execução isolada com a mesma entrada aceita, também restaurada antes do
teste. São comparados **128 KiB byte a byte, 16 registradores, contador e
instante/fase exatos do clock próprio**. A falha de rollback retém a transação e recusa o
consumidor, depois permite retry. O corpus novo não executa MMIO; entradas,
IRQs, timers e observadores dos testes anteriores mantiveram seus traces
e estados de referência.

Esse escritor é uma entrada de memória de laboratório, não um ensaio
completo do controlador DMA. O checkpoint nativo utilizado continua
limitado ao perfil ARM exclusivo. Não se estende o resultado a serviço,
coorte, Xtensa ou AVR especulativo.

## Aplicação e reconstrução

A alteração do layout de Scheduler exige recompilar os consumidores.
A base recompilou onze unidades por compilador; o refinamento de renovação
recompilou Scheduler e o teste novo, reutilizando nove objetos por compilador
somente após conferir comando, dependências e hashes. Os fontes anteriores
e as campanhas intermediárias permanecem separados da campanha final.
O executável principal do Core também foi reconstruído por CMake/Ninja,
com as dependências do header, sem substituir a instalação.

A regressão pelo editor repete a carga do sketch Arduino original nos dois
AVRs, seis fatores e troca, Stop/Start e provedores GCC/MSVC. A publicação
exige as **32 épocas / 18 processos**, incluindo dois firmwares negativos,
e igualdade dos históricos com o aceite anterior de
[tempo Arduino no editor](AVR_TEMPO_ARDUINO_EDITOR_R07.md).
O fluxo de páginas/ACK é real; a moldura VS Code continua simulada.

O provedor ARM de checkpoint e os provedores AVR foram reutilizados por
hash. Não houve reconstrução nativa, promoção de DLL ou benchmark. No
máximo dois compiladores foram executados simultaneamente, com um job em
cada build. O logger do computador foi preservado; sua telemetria não faz
parte da evidência publicada.

O refinamento passou novamente os 166 processos. O main teve três passos
finais de build, depois dos 18 da atualização de layout. A regressão final
passou as 32 épocas / 18 processos e seus hashes digitais/analógicos e
bordas coincidiram com a campanha anterior, em todas as combinações.

[Manifesto e pacote textual](execucao/r10-speculation-access/manifesto.json):
**221 entradas**, SHA-256 do ZIP
`faccc39b452f8c62195901e0775f7da637515fa8cff437e04319e35aa7f4f8d0`.
Inclui snapshots próprios, logs, traces decodificados e as amostras do editor.
Exclui binários, corpos de fontes do SDK e logs privados do computador.

Reprodução: `test_speculation_frontier.py --native RELATORIO_SDK
--checkpoint RELATORIO_CHECKPOINT --fence RELATORIO_BARREIRA
--causal RELATORIO_CAUSAL --vs BUILDTOOLS --output SAIDA_NOVA`.
`--reuse-objects RELATORIO_BASE` exige uma base sem objetos herdados e
confere closure e comando de cada objeto antes de reutilizá-lo. Os
relatórios finais são `campaign-v2`, `main-v2` e `editor-v2`, na raiz de
`%TEMP%/lqemu-speculation-access-current.txt`. Comandos e dependências
estão no pacote; o ambiente SDK/toolchains continua explícito e externo.

## Limites e próximos gates

A proteção cobre as duas entradas sincronizadas citadas. Outros mutexes
de placas, ponteiros brutos/aliases e acessos fora desses callbacks ainda
precisam participar de uma reserva completa. Acessos atômicos ao instante
aceito do Scheduler não passam por essa barreira e não passam a publicar
tempo futuro. A API não confirma CPU especulativa: o fence continua
terminando em aborto, inclusive antes de outros callbacks.

Faltam inventário/adesão dos demais produtores e observadores, aceitação
atômica, integração de lotes maiores no driver e ganho medido. O caminho
normal de produção não chama a nova reserva e continua com seus grants
anteriores. Não houve medição de seu custo nem correção demonstrada de
IRQ100k. Também permanecem os gates das sete plataformas e fidelidade,
lifecycle global, velocidades/soak de CPU/FPGA/CLP/áudio/gráficos e
SDK/fontes/notices/CI/distribuição. A meta integral da auditoria segue ativa.
