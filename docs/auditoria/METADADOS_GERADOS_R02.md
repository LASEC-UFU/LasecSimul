# Replay ARM sem entradas congeladas de out-module

A receita v8 continua o [replay configurado](REPLAY_CONFIGURADO_R02.md) e
retira as quatro entradas restantes de `fs/native/out-module/`:
`compile_commands.json`, `build.ninja`, `block.syms` e `qemu.syms`.
Elas ficam ausentes da tabela e do pacote físico. O replay não conserva
esses corpos sob outro nome; reintroduzi-los recusa o pacote.

A tabela passa de 1.645 para 1.641 templates. Isso não significa ausência
de fontes congelados por versão, de oráculos históricos ou de dependências
externas. A árvore completa de configuração, o SDK completo e o SDK de
compilação continuam explícitos; seu provisionamento integral permanece
pendente. Os demais gates da auditoria não são encerrados por essa contagem.

## Conferência dos metadados novos

O configure produz novamente `build.ninja` e `compile_commands.json` em
uma área nova. O replay verifica os 2.090 descritores completos usando uma
assinatura da representação normalizada de fontes, destinos, diretórios
e argumentos. A assinatura deriva do descritor histórico verificado durante
a preparação e é fixada como oráculo deste perfil. Alterar a assinatura e
recalcular o hash da receita não autoriza uma nova configuração.

São preservadas a ordem dos argumentos, a ordem dos includes e as macros.
Somente caminhos de relocalização e identificadores de objetos/dependências
nas opções de saída são normalizados. O arquivo histórico de comandos não
é necessário durante o replay. A procedência conserva seu hash e a receita
v7 pai, vinculada à evidência já publicada.

O novo Ninja precisa produzir exatamente os 287 descritores de geração do
plano vinculado: um QAPI, 258 trace e 28 auxiliares/decodificadores. Os
descritores são extraídos e comparados antes da geração nativa. O replay
conserva o plano estruturado e seus oráculos, sem carregar o Ninja antigo.
Essa comparação não reconstrói os metadados antigos a partir dos hashes.

## Respostas vazias do linker

`block.syms` e `qemu.syms` eram arquivos vazios lidos por `@block.syms` e
`@qemu.syms` no comando de link. A preparação confere o conteúdo vazio e o
validador vincula os hashes ao pai publicado. A v8 retira exatamente esses
dois argumentos, sem criar arquivos vazios substitutos. Outras mudanças no
link são recusadas. A verificação final deve conferir que a expansão dos
response files antigos é idêntica ao novo comando normalizado.

## Controles e campanha

Passaram os 22 controles de configuração adaptados para v8 e 17 controles
de metadados, totalizando 39 observações. Incluem correspondência de todos
os descritores antigos/novos, mudança de include, ordem de includes,
macro e fonte, comando de geração adulterado, assinaturas alteradas com
hash da receita atualizado, mudanças no link/evidência/pai, reintrodução
dos quatro arquivos e equivalência dos dois response files vazios.

A configuração nova passou pelos seis headers, pela assinatura dos
2.090 descritores e pelos 287 comandos extraídos do Ninja. A reconstrução
compilou as 722 unidades sem reutilizar objetos e ligou a DLL candidata
de SHA-256 `83d4ebe18fadc13cb22e35b54cfe7157c025e9b44bd770a6e9a8366534c89700`.
Foram preservados os comandos de compilação e as 2.161 dependências.
A expansão dos dois response files antigos, ambos vazios, coincidiu
exatamente com o novo comando de link normalizado.

Dos 2.099 templates originais, 2.087 conservaram os bytes históricos,
oito decodificadores corresponderam aos hashes canônicos certificados e
quatro entradas de metadados deixaram de existir. Os seis headers de
configuração permanecem historicamente idênticos, agora gerados por fontes.

Passou o corpus congelado de 147 processos: 20 clientes, 12 Scheduler,
48 Arduino e 67 HAL. Houve 143 traces brutos idênticos; os quatro
restantes diferiram somente no contador diagnóstico de polling idle
coberto pelo normalizador anterior. Passaram 16 observações adicionais
desse contador e oito controles negativos do normalizador. Foram
preservados 203 exports, imports e o objeto de recurso. Os clientes Core
não foram recompilados, e a DLL não foi promovida aos marcadores atuais.
O host atualizado verificou a leitura dos pacotes v4 a v7 sem refazê-los.

A [evidência textual](execucao/r02-metadados-gerados/manifesto.json) contém
1.331 entradas, com SHA-256 do ZIP
`eca8198475cb734d7a55f47cbae950f06cbc6c072a24918226a32ccc68e39159`.
O [registro de preparação](execucao/r02-metadados-gerados/preparacao-metadados.json)
vincula a assinatura capturada ao hash da receita publicada. A evidência
inclui os descritores normalizados da configuração nova, metadados e
instrumentos próprios. Não contém o Ninja nem o arquivo de comandos antigos,
fontes/headers SDK, stdout de probes, binários ou logs privados do PC.

Não há ganho de desempenho medido nem promoção automática do provedor
atual. Fontes/notices/licenças, SDK, CI independente, variantes, hardware,
lifecycle, precisão, desempenho sustentado e velocidades globais continuam
abertos. A meta integral permanece ativa.
