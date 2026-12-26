# Memória encapsulada no carregamento de firmware

Esta continuação de R01/R10 dá uma autoridade concreta ao proprietário das
imagens de memória. O caminho de arquivo da Session usa armazenamento
encapsulado; mapas legados e imagens mistas continuam desconhecidos. A condição
do controlador DMA e a condição do proprietário são verificadas separadamente.

## Caminho de produção e observações

`CheckedMemoryStorage` mantém o armazenamento e seus aliases sem publicar
ponteiro host, vetor mutável ou operação de resize. `info` só retorna endereço
guest, tamanho e permissões. `read` entrega uma cópia e verifica limites e
permissões. A fábrica por cópia não conserva um alias para o buffer de entrada;
alterar esse buffer ou a cópia retornada não altera o armazenamento.

O carregador de arquivos pode encapsular a alocação já criada por
`LqChipMemory`, sem duplicar seu conteúdo. Preserva o plano ELF/raw, permissões,
endereços, alinhamento e aliases. No modo gerenciado, os campos legados
`bytes`, `owner` e `host` não acompanham o mapa. A carga direta de arquivos
conserva o modo legado por compatibilidade; a Session força o modo gerenciado
nas rotas de arquivo individual e de grupo, sem opção nova na UI.

O runtime é o único consumidor autorizado a obter vistas mutáveis para mapear
CPU e controlador. A vinculação identifica o runtime e sua thread. Depois
dela, uma observação pública precisa ocorrer na dona e com a visão de estado
aceito disponível; a tentativa revoga a declaração antes de ler dados.
Leitura por outra thread ou durante reserva privada é recusada. A consulta
de prontidão verifica apenas metadados, sem executar a CPU ou copiar RAM.

```mermaid
flowchart LR
    F[Arquivo ELF/raw] --> S[Armazenamento encapsulado]
    S -->|vista interna vinculada| N[CPU e barramento]
    S -->|read na dona e fora da reserva| C[Cópia para observação]
    S -->|thread estrangeira ou reserva privada| R[Recusa e revogação]
```

As vistas permanecem vivas durante o uso nativo. O runtime só libera a
vinculação após encerramento nativo bem-sucedido. A cópia pode então ser
consultada no estado frio, inclusive por quem reteve o objeto. Essa retenção
é propriedade explícita do observador, não vazamento de uma sessão nativa.
A classe não permite vinculação simultânea a dois runtimes; compartilhamento
gerenciado entre MCUs ainda precisa de contrato próprio. O caminho legado
permanece disponível sem receber uma declaração positiva de propriedade.

## Publicação da autoridade

Todo runtime registra o proprietário das imagens como produtor
`BorrowedMemory`, inclusive quando o adaptador não implementa DMA. Somente
uma imagem inteiramente gerenciada e vinculada ao mesmo runtime pode publicar
essa condição. Um único mapa legado conserva a declaração desconhecida.
Não se usa `shared_ptr::use_count`, ausência de uma escrita observada ou uma
flag de exclusividade fornecida pelo chamador como prova.

A preparação revoga as declarações anteriores, exige runtime saudável,
instante aceito exato e visão disponível. A autoridade gerenciada recebe
horizonte finito de até 1 ms. Ela descreve o controle dos detentores e das
observações, não RAM constante ou estabilidade temporal da CPU. DMA e
periféricos têm suas próprias declarações e prazos. A interseção global
continua recusada enquanto NativeCpu ou outras fontes não estiverem cobertas.

## Evidência funcional

- 192 processos funcionais GCC/MSVC e 23 controles negativos. Os dois novos
  processos verificam independência da entrada/saída, limites, permissões,
  ausência de vistas cruas e leitura fria por outra thread. Dois mutantes
  substituem a cópia por ponteiro emprestado ou ignoram a permissão de leitura.
- Cliente ligado ao Main atual: sete processos positivos e sete negativos.
  Inclui os controles anteriores, imagens gerenciada e mista, carga real pela
  Session e comparação fria do carregador com o formato legado.
- Três processos novos de runtime usam uma época nativa e duas sondagens
  cada. Na imagem gerenciada, só NativeCpu permanece desconhecida na condição
  limpa; na mista, o proprietário continua desconhecido. Estado sujo conserva
  também as recusas do controlador/periféricos. Nenhum caso aceita tempo futuro.
- A CPU real grava `0x5a` na RAM gerenciada. A observação aceita confirma o
  valor; o buffer original continua com o padrão alterado pelo teste. Leituras
  privadas e estrangeiras são recusadas, e a leitura fria após Stop passa.
- Os três controles reais novos permitem observação privada, certificam uma
  imagem mista ou desviam a Session para o carregamento legado. Todos são
  detectados. O teste frio conserva bytes e aliases entre os dois formatos.
- 28 replays HAL/DMA F411 com armazenamento gerenciado, leitura de RAM pela
  API de cópia e descarte da referência do observador antes de verificar a
  retirada dos leases. RAM, MMIO, IRQ, invalidações e relógios coincidem com a
  referência. Os SDKs e firmwares não foram modificados.
- Main/seis CTests, Session/comandos e controle, 182 replays DMA e controle,
  e 56 épocas do editor F411 nos dois locais de execução aprovados.
- Uno e Leonardo passaram 32 épocas do editor, em 18 processos, com sketches
  Arduino originais. Os 16 positivos cobrem os sete fatores/troca com provedor
  MSVC e Livre com provedor GCC; dois negativos retiram o delay. As capturas
  mantêm 1.251 linhas, seis bordas e o prefixo além do ring de 1.024.

O Core nativo usado nesses clientes é MSVC. O corpus de primitivas também
passa com GCC; isso não substitui uma reconstrução e replay completos do novo
Core GCC. A moldura VS Code dos testes é simulada. As rotas genéricas de
arquivo foram alteradas, mas a nova composição ainda precisa de regressão
específica de SAM3X e Xtensa e de certificação das sete plataformas.

O Main usa cache de desenvolvimento verificado; não é build limpo. A DLL ARM
v9 permaneceu a mesma, sem reconstrução nativa ou mudança de ABI/grants.

## Desempenho e registro

A comparação usa um cliente IRQ100k gerenciado, com as leituras encaminhadas
à thread dona e cópias de RAM. A referência conserva o cliente legado da
etapa `fc8882c11`. Foram 56 janelas, sem compilação, profiling ou outra campanha
concorrente, usando a mesma DLL v9 e sem ampliar grants. Os 28 resultados
candidatos identificam explicitamente o armazenamento gerenciado. RAM
completa e 20.006 operações MMIO permaneceram iguais à referência.

| Backend | Razão mediana dos 14 pares | Pares mais rápidos | Mediana referência | Mediana candidata |
|---|---:|---:|---:|---:|
| Exclusivo | 1,003456 | 8/14 | 0,293893x | 0,295050x |
| Serviço | 0,999080 | 6/14 | 0,305866x | 0,305151x |

Não há ganho relevante demonstrado. O exclusivo teve medianas candidatas
ligeiramente maiores nos dois blocos, 0,295250/0,294851x contra
0,294314/0,293472x. O serviço ficou acima no primeiro e abaixo no segundo,
0,306411/0,304107x contra 0,306024/0,305827x. A dispersão entre pares não
permite atribuir uma diferença pequena à encapsulação. O resultado continua
abaixo de tempo real.

Há custo de metadados, vinculação e cópia nas observações. O carregamento de
arquivo encapsula a alocação existente; a fábrica por cópia aloca uma imagem
independente. Não se afirma custo zero, redução de RSS ou ganho de throughput.

O [manifesto e pacote textual](execucao/r10-owned-memory/manifesto.json)
preservam recibos, fontes próprios, logs e referências HAL/AVR. O leitor
verifica a independência das cópias, recusas, imagem mista, rota de arquivo,
históricos, RAM/MMIO e estatísticas sem carregar DLL. Dezesseis controles
renovam hashes após adulterar as alegações e precisam ser recusados. Os seis
pacotes anteriores continuam legíveis. Binários, corpos de SDK, configurações
e telemetria do PC não são publicados.

A primeira publicação local foi recusada pelo leitor ao encontrar nomes
relativos nos logs AVR. O leitor e seus controles passaram a resolver o
artefato correspondente e renovar também o hash do comando. A segunda
publicação passou; a primeira foi preservada. O replay HAL legado e o cliente
IRQ legado desta rodada permanecem diagnósticos locais; os resultados finais
acima usam explicitamente os clientes gerenciados.

O pacote local validado está em
`build/lqemu-dev/f411-main-v9-owned-memory-6af4a3e0`. O coletor do PC foi
mantido ativo.

```powershell
python engine/integration/qemu-static/verify_input_domain_evidence.py docs/auditoria/execucao/r10-owned-memory
```

## Gates restantes

Faltam cobertura temporal de NativeCpu, solver/settle, entradas externas,
artefatos, FPGA, CLP, Python, áudio e consumidores de gráficos; autoridade
sobre mapas legados e compartilhamento gerenciado entre MCUs; aceitação de
tempo futuro e lotes reais em produção. IRQ100k/tempo real, velocidades
sustentadas 1,00x–3,00x/Livre, fidelidade/hardware, soak/RSS, UI real e
fontes/SDK/notices/CI/distribuição continuam na meta integral ativa.
