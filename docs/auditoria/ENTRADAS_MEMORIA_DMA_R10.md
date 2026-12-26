# Prontidão do barramento DMA e proprietários da memória

Esta continuação de R01/R10 integra a prontidão do barramento checked ao
prazo dos periféricos STM32. Distingue a condição demonstrada pelo controlador
da autoridade sobre o armazenamento compartilhado. A primeira pode ser
publicada; a segunda continua desconhecida.

## Condição demonstrada

`CheckedMemoryBus::inputWindowReady` é uma consulta pura de metadados. Exige
barramento vinculado, thread dona, guarda instalada e fila de invalidações
vazia. Não chama a guarda, não drena registros, não lê/escreve RAM, não
executa a CPU e não calcula um prazo próprio. A ligação e a liberação
conservam o contrato de serialização existente; não é uma API de leitura
concorrente com essas operações.

`CheckedMemorySource::checkedMemoryInputReady` retorna falso por padrão.
Um adaptador antigo, sem capacidade implementada, permanece desconhecido.
O adaptador DMA STM32 encaminha a consulta ao barramento vinculado e exige
que sua guarda de periféricos ainda esteja viva.

Na preparação anterior à sondagem, o runtime primeiro revoga a declaração
de memória anterior. Só publica a condição do controlador se a instalação
da guarda tiver sido confirmada, a consulta de prontidão passar e existir
prazo positivo dos periféricos. Usa exatamente o mesmo prazo limitado por
RCC/timers/USART/DMA e pelo teto de 1 ms da etapa anterior. Estado sujo,
transação pendente, escrita não invalidada, capacidade ausente ou instante
incompatível conservam a declaração desconhecida. Os acessos continuam
revogando antes de expor ou alterar memória.

## Autoridade que ainda não foi demonstrada

Os leases atuais contêm ponteiros host e referências compartilhadas. Uma
fila DMA vazia não prova que todos os outros detentores da RAM obedecem à
barreira de estado aceito. O runtime registra esse fato como outro produtor
`BorrowedMemory`, separado da condição do controlador e mantido desconhecido.
Não há nova declaração de exclusividade baseada apenas em `shared_ptr`,
contagem de referências, ausência de uma escrita observada ou nome do perfil.

No ensaio real, a entrada limpa cobre a categoria do controlador, mas ainda
restam dois produtores desconhecidos: NativeCpu e os demais detentores da
memória. Uma entrada GPIO suja acrescenta as declarações desconhecidas de
periféricos e controlador. A janela global continua recusada nos dois casos.
Um controle que publica indevidamente a condição dos outros proprietários
é detectado pelo teste. Esta separação permite prosseguir com a cobertura
de cada proprietário sem tratar a capacidade DMA como prova da RAM inteira.

## Validação

Passaram 190 processos funcionais GCC/MSVC e 21 controles negativos.
Os dois processos novos exercitam dez cenários por compilador, incluindo
2.000 consultas puras, ausência de guarda, escrita pendente, leitura por
alias sem perder a invalidação, dois aliases registrados, drenagem aceita,
thread estrangeira, liberação e capacidade não implementada. Três mutantes
retiram separadamente as exigências de fila vazia, thread dona e guarda.

O cliente ligado aos objetos do Main passou três processos positivos e
quatro negativos. A Session/Runtime real verifica publicação automática
para o controlador limpo, recusa quando sujo, manutenção dos outros
proprietários desconhecidos e recusa privada sem registrar falha de
dispositivo. O controle novo publica indevidamente os outros proprietários.
Os controles anteriores de guarda do timer, prazo ampliado e registro
indevido de falha continuam sendo detectados. CPU ARM restaura os 128 KiB
de RAM, 17 registradores e o relógio próprio completo.

A campanha HAL/DMA F411 encaminha agora tanto a guarda de periféricos quanto
a guarda/prontidão do barramento no tracer. Seus 28 casos preservaram os
registros de referência. Passaram ainda seis CTests, o cliente de comandos
da Session/um controle, 182 replays DMA/um controle e 56 épocas de editor
em dois locais de execução. Os históricos do editor permaneceram iguais
nas solicitações Livre, 1,00x–3,00x e troca de fator. A superfície VS Code é
simulada pelo teste, sem alegação de UI real ou taxa sustentada nesta campanha.
O Main foi recompilado com cache de desenvolvimento; o provedor ARM v9 não
mudou. Não é prova de build limpo ou distribuição reconstruível.

## Desempenho e evidência

Foram comparadas 56 janelas IRQ100k com a etapa `9acff9de7`, usando a mesma
DLL v9 nos dois lados e sem compilação, profiling ou outra campanha concorrente.
RAM completa e 20.006 operações MMIO permaneceram iguais. Não mudaram os
grants nem a seleção padrão de admissão.

| Backend | Razão mediana dos 14 pares | Pares mais rápidos | Mediana referência | Mediana candidata |
|---|---:|---:|---:|---:|
| Exclusivo | 0,996039 | 5/14 | 0,296860x | 0,295834x |
| Serviço | 0,994459 | 4/14 | 0,307554x | 0,306658x |

As razões medianas pareadas indicam pequena piora observada, aproximadamente
0,40%/0,55%, com dispersão. No exclusivo, os dois blocos de sete pares ficaram
abaixo das referências: 0,294881/0,296070x contra 0,296838/0,296883x.
No serviço, o primeiro bloco ficou abaixo e o segundo acima:
0,305892/0,307598x contra 0,309092/0,306044x. Não há ganho demonstrado nem
atribuição precisa de todo o custo à consulta, que só roda na preparação
da sondagem. IRQ100k continua abaixo de tempo real.

O [pacote textual e manifesto](execucao/r10-memory-input/manifesto.json)
preservam os recibos, fontes próprios, logs e referências HAL. O leitor
confere os cenários de memória, a recusa da falsa declaração de propriedade,
o runtime real, os traces e as estatísticas sem carregar DLL. Doze controles
renovam hashes após adulterar as alegações e precisam ser recusados. Os cinco
pacotes anteriores continuam legíveis pelo leitor atualizado.
Não são publicados binários, corpos de SDK, configurações ou telemetria do PC.

O pacote local validado está em
`build/lqemu-dev/f411-main-v9-memory-input-d5e14272`. O coletor do PC foi
preservado ativo.

```powershell
python engine/integration/qemu-static/verify_input_domain_evidence.py docs/auditoria/execucao/r10-memory-input
```

## Continuação da meta integral

Falta uma autoridade verificável para cada detentor/observador da RAM, além
da cobertura de NativeCpu, solver/settle, entradas externas, artefatos,
FPGA, CLP, Python, áudio e consumidores dos gráficos. Não houve aceitação de
tempo futuro, aumento de grants ou ativação de lotes contínuos em produção.

IRQ100k em tempo real, velocidades sustentadas 1,00x–3,00x/Livre, fidelidade e
hardware das sete plataformas, soak/RSS, UI real e fontes/SDK/notices/CI/
distribuição permanecem abertos. A meta completa da auditoria continua ativa.
