# Reconstrução completa do perfil de admissão — R02

Atualização posterior: o [runtime restaurado do SDK](SDK_RUNTIME_REBUILD_R02.md)
substitui o launcher Python e o SDK instalados no caminho da configuração,
com novo build das 722 unidades e replay de 706 processos. Os payloads
nativos são os mesmos; a composição anterior e seus limites ficam preservados
abaixo. A variante nova ainda não prova bootstrap/CI ou fechamento de syscalls.

O perfil de 14 payloads próprios passou na reconstrução integral e no replay funcional. A API de admissão deixa de depender somente da composição incremental de três unidades: existe agora uma DLL com **722 unidades recompiladas**, configuração/geração refeitas e nenhum objeto nativo anterior reutilizado. Esta é a conclusão da campanha iniciada no [preflight](PERFIL_ADMISSAO_PREFLIGHT_R02.md), não da auditoria inteira.

## Pacote e fontes

O pacote relocável mantém os cinco payloads de recuperação/cache/fila e incorpora os oito arquivos da capacidade por instância e a definição explícita de exports. Quatro arquivos são inclusões novas na árvore materializada. O carregador fixa hashes antes/depois e os payloads exatos; o pacote tem inventário de **1.694 arquivos** e conserva seus bytes após o build. A cópia em caminho com espaços foi usada para reconstruir; pacote-base e artefatos anteriores ficaram intactos.

Identidades:

- Perfil: `d997c8f7a5f675fa7dda8fdf5a782cbf1157b0155e0d85a2114f0ad0eb4d4b79`.
- Pacote: `819429732dca36afc6d616e1672b3a0439b85a67e4bdc3efc2805c78ca37f36d`.
- Receita composta: `a9cbbba909afd658a355b420230192b92b81108c3c475c5e7be60b8efbc7e754`.
- DLL principal: `eab6045f4f599b12a8d470a877dcd815423a29762dfea8697f7397d3f118be1d`.

A configuração regenerou seis headers, conferindo 2.090 descritores e 287 comandos. A geração refez 632 saídas diretas e conferiu 1.427 grafos de decodificadores. Foram vinculados por hash **2.326 arquivos materializados/gerados e 2.165 dependências efetivas**. Nenhuma dependência efetiva do compilador ficou dentro do workspace original; a árvore materializada e o SDK declarado forneceram esses arquivos.

A compilação usou no máximo dois workers, em diretórios novos. Os comandos `compile-0000` a `compile-0721` e os hashes dos 722 objetos foram verificados. Isso inclui a unidade de recurso recompilada, além do preflight separado de recurso; bibliotecas do SDK continuam sendo entradas externas fixadas por hash.

## Exports, imports e variante legada

A DLL principal tem **204 exports**: os 203 nomes e ordinais anteriores preservados e o lookup opcional no ordinal 204. Os 22 imports e o recurso Windows permanecem iguais à referência; o objeto de recurso também é byte idêntico.

Os mesmos objetos novos foram religados com a definição original, produzindo uma DLL com exatamente os **203 exports/ordinais anteriores**, sem lookup de admissão. Nenhuma unidade nativa antiga foi usada nessa variante. Seu SHA-256 é `1a6d37bed15a32b399d06c87e3bcd9000a8df815ddf146c0c80bbfcfa6eff693`.

A capacidade continua experimental e **desligada por padrão**. Disponibilizá-la na DLL não amplia grants do circuito, não habilita o caminho contínuo e não altera a checked v2.

## Campanha funcional

| Campanha | Processos e alcance |
|---|---|
| API C | 96: 32 referência anterior, 32 DLL nova com admissão desligada e 32 ligada; oito padrões, dois clocks e exclusivo/serviço de uma CPU |
| Wrappers C++ | 23: cinco com a DLL principal, três com a legada reconstruída, três de referência e 12 provedores ABI malformados recusados antes de criar CPU |
| Scheduler | 432: nove programas, dois clocks, duas origens e seis fatores; referência contínua de uma instrução versus admissão discreta, ambas com a DLL nova |
| Corpus anterior | 147: 20 clientes, 12 Scheduler, 48 Arduino SAM e 67 HAL F411/F401, todos selecionando a DLL reconstruída |
| Aplicativo/editor | Oito processos: sete sequências positivas/28 épocas e um controle negativo GPIO no lugar de HAL |

São **706 processos de campanha**, dos quais 656 selecionam a DLL principal reconstruída, três a variante legada nova, 35 as referências anteriores e 12 provedores artificiais de ABI. Os 44 controles de preflight são separados dessa contagem: 13 do perfil antigo, 21 do novo e dez do pacote. Os 21 do perfil novo foram repetidos com o manifesto final, sem mudar sua identidade.

Na API C foram preservados eventos, registradores, posição/fase racional, subsequência de estados e RAM final completa. Os casos com a DLL nova também exercitaram geração/revisão, reset/reabertura, recusas, reentrada e getter fora do owner. O runner C++ passou a conferir explicitamente o hash da DLL legada; seus snapshots históricos do Scheduler são identificados por caminho e digest, sem ignorar divergências arbitrárias.

O Scheduler conservou as 5.616 observações quietas, eventos e RAM entre os pares. O programa que começa com MMIO esperou a primeira borda aceita. Esses programas usam periférico de teste e não representam certificação física de todos os IPs. Os controles semânticos de Scheduler da campanha anterior não foram reexecutados aqui; a matriz positiva foi repetida com a DLL nova.

O corpus conservou os bytes esperados com as normalizações restritas já estabelecidas: tamanho do cache TCG de 64 MiB e contador diagnóstico de tentativas do cliente idle. O driver antigo está vinculado ao snapshot exato e não foi executado. Os executáveis Core desse corpus foram reutilizados por hash; não são uma reconstrução global do aplicativo.

O editor usou o executável principal atual do marco de integração discreta e a DLL nova, mantendo a opção discreta desligada e a superfície VS Code simulada. As 28 épocas se dividem em 14 HAL e 14 GPIO. Os 14 históricos HAL de 601 linhas conservaram os hashes digital `625bcde5804e805ec303a589aac5d2ee8a04a0050e50bd7a9feff73be70209ef` e analógico `c39424c366887b34a22926ff5c38582af041755dca5d87c839fbdece44c36f62`.

## Reprodução e limites

A entrada de empacotamento está no [preflight](PERFIL_ADMISSAO_PREFLIGHT_R02.md). O launcher copiado verifica seus módulos locais, limpa PYTHONPATH/PYTHONHOME do subprocesso, executa fora do repositório e confere novamente o inventário ao terminar. O recibo liga comando, cwd, retorno, manifesto e relatório da reconstrução.

O SDK de compilação, os fontes/SDK/Python de configuração e o Python de geração continuam sendo parâmetros externos. A configuração ainda exige área sem espaços. O interpretador de configuração foi explicitamente fornecido a partir do workspace; ausência de dependências C/C++ no workspace não prova fechamento de todos os syscalls ou acessos do interpretador.

Não houve substituição do provedor instalado, geração de instalador, rebuild independente do SDK, prova de CI limpo, aceite de fontes correspondentes/notices/licenças ou distribuição. O perfil fecha as alterações próprias desta capacidade; não transforma os 722 fontes nativos e suas dependências em código integralmente próprio.

Não há medição nova de throughput, correção de IRQ100k ou explicação causal dos 1,11x/1,71x históricos. Os fatores exercitaram correção funcional e preservação de dados; a taxa sustentada global ainda precisa ser demonstrada. Permanecem abertos reserva/rollback para entradas contínuas, matriz ligada com timers/DMA/atomics/debug/clocks, sete plataformas/periféricos/fidelidade física, lifecycle terminal/unload/restart, soak/RSS integrado, SDK/CI/licenças/distribuição e as velocidades globais de CPU/FPGA/CLP/áudio/gráficos. **A meta integral permanece ativa.**

## Evidências

O [manifesto final](execucao/r02-admission-profile-build/manifesto.json) e o [pacote textual](execucao/r02-admission-profile-build/evidencia-texto.zip) contêm **790 entradas**: fontes próprios do perfil, catálogos, ferramentas, receitas, comandos, relatórios, snapshots históricos e logs funcionais selecionados. SHA-256: `b986b44d0032d1ec76a9bfc7e66dedcb9ce543a198d5f99dfcac11036eb0c071`.

O pacote de preflight permanece preservado com seus gates originalmente pendentes. O novo pacote registra o aceite posterior. Ambos excluem executáveis, objetos, fontes SDK, stdout de compiladores e logs privados do PC.
