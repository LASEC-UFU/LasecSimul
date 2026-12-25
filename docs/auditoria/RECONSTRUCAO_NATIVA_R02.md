# R02: reconstrução nativa e pacote de fontes relocável

Continuação em [SDK relocado](SDK_RELOCAVEL_R02.md): a composição ARM
posterior foi reconstruída nas 916 unidades com fontes e SDK copiados
para outros diretórios, removendo o vínculo absoluto dos requisitos do
SDK e explicitando o sysroot. Passaram 147 processos do corpus; os quatro
contadores diagnósticos variáveis de idle são registrados separadamente
dos 143 traces brutos idênticos. A entrega não fecha os gates de geradores,
fontes/notices correspondentes, disponibilização do pacote e CI limpa.

Em 22/12/2026, o provedor checked ARM de referência foi recompilado a partir de fontes em dois diretórios novos: primeiro com as receitas recuperadas do build antigo; depois com um pacote de fontes copiado para outro caminho. Foram recompiladas **916 unidades em cada execução**, incluindo todos os membros dos dois arquivos nativos e o recurso Windows. Nenhum objeto nativo antigo foi reutilizado.

Esta entrega avança R02 e a rastreabilidade técnica de A08. Não conclui a auditoria, não aprova distribuição/licenças e não demonstra sessões reutilizáveis no mesmo processo.

Continuação em 24/12/2026: [recurso Windows próprio](RECURSO_PROVEDOR_R02.md)
trata a identidade DLL e o ícone herdado em uma nova receita. Os comandos
com 16 jobs abaixo registram a campanha histórica; para novas execuções
neste PC, o limite é **dois jobs**, com fases sequenciais. A nova receita
recusa `-O` antes de criar a saída, corrigindo a ausência dessa guarda no
replay congelado antigo. As identidades e evidências antigas não mudam.

## Identidade e evidências

- Referência preservada: `f01df128d0162248af744ccee32f91fbf36f85c4aea23cd4eb694236e40290c2`.
- DLL reconstruída pelo pacote relocado: `9ece0fe4375ae64f0f8f2f23c6eaf87f2ed91e7c1c785f3093baff3f50612e37`.
- Pacote: 2.092 arquivos de fontes, auxiliares e notices; 421 requisitos externos instalados, todos no SDK UCRT64 ensaiado.
- Fechamento observado pelo compilador: 2.455 dependências, dentro das fontes relocadas ou do conjunto externo declarado. Nenhuma dependência PCH/GCH foi observada.
- Os 199 nomes exportados e sua ordem coincidem: 169 pixman, 26 slirp e 4 LQEMU. Isso preserva a comparação; não aprova a necessidade de todos esses exports.
- `version.rc_version.o` foi regenerado com `windres`, a partir de `version.rc`, configurações, cabeçalhos e ícone. O objeto resultante é byte a byte igual ao original. A revisão jurídica dos recursos continua pendente.
- O provedor aceito, seus objetos vinculados e os cinco artefatos protegidos mantiveram os hashes anteriores.

O [manifesto](execucao/r02-source-rebuild/manifesto.json) vincula o [arquivo de evidências textuais](execucao/r02-source-rebuild/evidence.zip). Ele contém relatórios, comandos, receitas, logs e snapshots dos nossos scripts; não contém DLLs, objetos ou fontes de terceiros. Os caminhos absolutos nos relatórios são históricos e identificam as entradas efetivamente usadas.

## Procedimento executado

O helper [rebuild_checked_provider.py](../../engine/integration/qemu-static/rebuild_checked_provider.py) valida o manifesto aceito e suas fontes/objetos, recupera receitas do compile database e das sobreposições aceitas, varre dependências e recompila os 916 objetos. Recria `libqemuutil.a` e `libfdt.a`, usando nomes únicos e arquivos de resposta para evitar o limite de linha de comando do Windows.

```powershell
python engine/integration/qemu-static/rebuild_checked_provider.py `
  --library "$Q/arm-frequency-library.json" `
  --candidate "$Q/arm-frequency-snapshot.json" `
  --build "$Q/out-module" --dist "$Fresh/provider" --jobs 16
python engine/integration/qemu-static/bundle_checked_provider.py create `
  --rebuild "$Fresh/provider" --native-root "$Q" `
  --project C:/SourceCode/LasecSimul --output "$Packet"
# Copiar o pacote para outro caminho antes da repetição.
python "$Moved/replay.py" build --packet "$Moved" --output "$NewBuild" --jobs 16
```

`$Q` designa a origem histórica registrada nos relatórios; as demais variáveis designam diretórios novos. A primeira recuperação ainda precisa dessa origem. A segunda execução usa o pacote movido e o SDK instalado, sem aceitar dependências nativas do scratchpad no fechamento do compilador/linker. Isso não é isolamento por chamadas de sistema nem prova de todas as configurações possíveis.

O ZIP local persistido é `engine/build/source-packages/lqemu-checked-89f8dc42a467ca6f.zip`, SHA256 `e99ba5a56db7c5f539f7a37499e8f5ac2ba84667a0ac8658371604f8b9190782`. Está ignorado pelo Git: não é uma entrega pública de fontes correspondentes aprovada. A receita tem SHA256 `89f8dc42a467ca6fb7ba4d0a36f0de26443f2896dd880e8c601a2214f1358018`.

Não há promessa de DLL byte a byte reproduzível: caminhos de debug e metadados podem variar. A igualdade do recurso é uma verificação separada. Reconstruiu-se a baseline `f01df...`; as sobreposições privadas posteriores de retirada de raízes não foram incorporadas silenciosamente.

## Validação funcional delimitada

| Verificação | Resultado |
|---|---|
| Clientes nativos GCC e MSVC na primeira reconstrução | passaram |
| Ciclo de vida com DLL relocada, GCC/MSVC | 12 observações passaram |
| Componentes reais CheckedCpuScheduler/checked host do Core | 108 casos passaram |
| Fonte alterada sem atualizar identidade | recusada antes da compilação nativa |
| Include apontando fora do pacote/SDK declarado | recusado antes da compilação nativa |
| Execução dos verificadores com Python `-O` | recusada |

Os 108 casos combinam relógios legacy/rational e fatores 1/1,5/2/2,5/3/Livre (`0`): 24 do Scheduler e 84 do Driver, incluindo cancelamento e exceções nas fronteiras de I/O. Foram compilados componentes reais do Core, não o aplicativo completo. Os 20 arquivos próprios de tradução e includes entre aspas foram identificados e comparados ao HEAD, normalizando apenas CRLF/LF. Não houve alteração desses fontes durante a compilação.

As observações nativas continuam mostrando **recusa de segunda sessão no mesmo processo** e execução independente em processos separados. Não demonstram integração multi-MCU, causalidade de fios, reutilização ou unload. Os testes de fatores não demonstram alcançar fisicamente 3x/Livre em toda carga, nem aceite de gráficos/FPGA/CLP/áudio. A regressão histórica de IRQ a 100 kHz ainda requer benchmark específico da composição final.

O runner de ciclo de vida passou a executar `SetEvent` e `wait` fora de asserts e a recusar `-O`. Os dois helpers de reconstrução também recusam `-O`. Essa última guarda foi acrescentada após a época das compilações; os snapshots exatos anteriores estão preservados em `own-tool-snapshots/` e `packet/replay.py`. O manifesto registra o alias do helper antigo para não confundir os bytes compilados com os publicados. As evidências históricas anteriores do runner permanecem identificadas separadamente; o aceite atual usa `lifecycle-gcc/` e `lifecycle-msvc/`.

## Ganhos e trabalho ainda necessário

O ganho concreto é remover a necessidade de objetos nativos antigos na reconstrução ensaiada e tornar explícitas as dependências de fontes, recurso e SDK. A primeira tentativa recompilou os objetos, mas encontrou `WinError 206` ao passar 449 membros diretamente ao arquivador; ficou sem aceite. Sua receita e helper foram preservados. A repetição usou arquivos de resposta e terminou. Não se alega preservação de um log bruto dessa exceção quando ele não existe no diretório de evidências.

O custo atual inclui reconstruir 459 membros de arquivos, dos quais 265 aparecem no mapa de link (259/449 e 6/10). Os demais não são automaticamente removíveis: o mapa desta configuração não prova inutilidade em todas as variantes. Há oportunidade mensurável de simplificar build e exports em uma campanha própria, com comparação de comportamento.

R02 ainda precisa: regeneração dos snapshots/configurações e seus geradores; provisionamento versionado do SDK; fontes correspondentes e notices das dependências externas; disponibilização do pacote em checkout/distribuição; revisão de obrigações por componente; CI em ambiente limpo. Nenhuma contagem histórica de “247 pendências” foi decrementada sem nova auditoria de licenças.

O próximo experimento de R01 deve separar serviço nativo e contextos, com duas CPUs de memória/estado independentes no mesmo serviço inicializado. R00–R10 continuam no [roteiro de execução](EXECUCAO_ROADMAP.md).
