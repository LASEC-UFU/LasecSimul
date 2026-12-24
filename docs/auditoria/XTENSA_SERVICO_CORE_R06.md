# Sessões Xtensa reutilizáveis no Core — R01/R06

Etapa posterior: [dois núcleos e RAM coerente](XTENSA_DOIS_CORES_R06.md)
amplia o serviço para dois slots do mesmo modelo/frequência. Os limites
de core 0 descritos abaixo pertencem à campanha inicial de um núcleo.

O provedor experimental agora oferece a capacidade opcional de serviço
`tcg-xtensa`, usando a ABI existente. O runtime nativo e seu core 0 permanecem
vivos entre firmwares; cada sessão recebe um novo handle, mapas, callbacks e
contador local. O Core seleciona ARM/Xtensa pelo modelo solicitado e consulta
clock/idle pelo nome da tabela CPU do serviço. Planos que misturam essas
arquiteturas são recusados antes de carregar o módulo.

Isso implementa o caminho de biblioteca fixada com sessões reutilizáveis
proposto em R01. Continua havendo **um serviço/core 0 e um boot nativo por
processo**, com frequência fixa. O fechamento final do serviço é terminal;
não promete outro bootstrap, unload da DLL ou multicore. O caminho checked
exclusivo anterior permanece disponível e foi repetido com a nova DLL.

## Fronteira entre firmwares

`open` só admite um slot sem sessão, com recibos anteriores concluídos.
Uma reserva duplicada ou close do serviço com sessão viva retorna EBUSY.
Índice/quantidade incompatível, descritor/modelo errado e argumentos inválidos
são recusados sem publicar um novo handle. A geração aumenta
somente depois de abrir a sessão com sucesso.

O fechamento de firmware fecha a admissão de pedidos de saída e aguarda os
pedidos admitidos, cancela IRQs externas e comparadores, retira break/watch,
desanexa os mapas e aguarda seus finalizadores/RCU. As referências a host e
callbacks só são apagadas depois do último recibo. A CPU, seus espaços de
endereços, clock, IRQs e timers alocados continuam pertencendo ao serviço.
Não se espera RCU sob BQL. O chamador conserva buffers/opaque até sucesso e
exclui todos os usuários antigos do handle antes da liberação/reabertura.

O reset nativo Xtensa deixa vários registradores anteriores intactos. A nova
época restaura explicitamente os campos arquiteturais da inicialização fria:
registradores visíveis/físicos/FPU, especiais/usuário, estado de janela/loop/
exclusivo, TLB/MPU e estado TIE S3. Nunca restaura ponteiros de QOM/AS/IRQ/
timers nem a sincronização do host. CCOUNT é rebaseado na origem nativa da
nova época; o clock racional do serviço não volta a zero. O reset comum
continua seguindo o caminho nativo; essa limpeza adicional é a fronteira
entre firmwares, não uma promessa de snapshot/load genérico.

## Tempo e Scheduler

As capacidades de sample/join/begin existentes são publicadas para Xtensa.
Sample é somente leitura: usa uma entrada no dono que não processa trabalho
pendente; esse trabalho causa recusa, em vez de mutação escondida na consulta.
Join/begin tratam apenas tempo já concluído, sem executar firmware ou cobrar
ciclos. Begin exige o slot sem sessão; sample informa geração, vínculo e
contador local. O relógio/idle do CPU usa a tabela `tcg-xtensa-service`.
Set_hz continua ENOTSUP; save/load também.

O host usa a origem/offset da época já existente no Core. O ensaio de circuito
deriva os deadlines de CCOMPARE de forma independente, incluindo fase que
restou do firmware anterior, quantização 32.32 ns do clock físico, amostragem
em ns do CCOUNT, yields nativos e borda de conclusão MMIO. A segunda/terceira
época não reaproveita cegamente os timestamps da primeira.

## Aceite desta etapa

- 16 processos GCC/MSVC, LX6/LX7, entradas par/ímpar e dono principal/worker:
  **2.112 épocas**. Incluem 1.000 sessões LX6/GCC e 1.000 LX7/MSVC.
  Conferem ELF/BSS, contador zerado por sessão, fase/tempo acumulados,
  geração, reserva duplicada, recusa de begin vinculado, consulta estrangeira
  recusada e saída assíncrona. Registrador envenenado, debug instalado e IRQ
  deixada ativa são limpos antes da próxima sessão; leases anteriores expiram.
- Cada processo também verifica metadados/create/close/unload antes do boot
  numa thread que termina. Após ativar, o módulo permanece fixado, e o dono
  RCU só é retirado no fechamento terminal.
- 24 processos de circuito com **três épocas cada (72 firmwares)**, nos dois
  chips, seis fatores e duas origens. Usam o loader de grupo/serviço real,
  Scheduler, MCU e solver com fonte de 3,3 V e resistor. WAITI/CCOMPARE,
  leitura/eco, timestamps, fase e retirada dos buffers passaram.
- Repetiram-se 16 sessões checked exclusivas, seus 24 circuitos e os 280
  processos AVR/F411/áudio/IPC do Core reconstruído em nova pasta. 79/80
  objetos comuns foram reutilizados por hash. As regressões nativas e seus
  controles estão discriminados no manifesto.

[Manifesto e evidência textual](execucao/r06-xtensa-servico-core/manifesto.json)
vinculam fontes, DLL/dependências, objetos protegidos e logs. Os scripts
`test_xtensa_service.py`, `test_xtensa_service_core.py` e
`analyze_xtensa_service.py` reproduzem/verificam a etapa, sempre em saída
nova. O build nativo usa a mesma receita `--checked-provider`; seu relatório
continua build-only até os clientes funcionais passarem.

O GPIO continua sendo o adaptador de laboratório, não o IP Espressif.
As 1.000 sessões são ciclos finitos de firmware dentro do serviço; não
certificam 1.000 reinicializações do aplicativo, RSS estável ou soak completo.
Ainda faltam rollback de bootstrap parcial, multicore, boot ROM/Flash/ESP-IDF,
IPs reais, corpus de aplicações e bancada física. Distribuição reconstruível,
soak/RSS, IRQ100k, capacidade sustentada, gráficos/áudio mistos e todos os
demais chips/gates da auditoria continuam abertos. A meta integral permanece ativa.
