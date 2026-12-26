# Reconstrução ARM com runtime do SDK restaurado

Continuação do [perfil de admissão](PERFIL_ADMISSAO_REBUILD_R02.md) e do
[SDK reobtido](SDK_REOBTIDO_R02.md). O objetivo desta entrega é retirar
o launcher Python e o SDK de configuração instalados no workspace do
caminho da reconstrução nativa. A auditoria integral permanece ativa.

## Perfil explícito e compatibilidade

A receita anterior conferia o hash do launcher Python do workspace.
O Python base dos pacotes restaurados possui outro hash, embora já
tivesse sido usado na campanha separada de configuração. A nova variante
declara `msys2-archive-configuration-sdk-v2`, com schema e descritor
fixados pelo verificador. Não aceita um digest arbitrário fornecido pelo
chamador como aprovação de um runtime diferente.

O descritor aprovado tem SHA-256
`0641a9aa0d38a9b09615f6fde55991bc130f4d507e89dfcfc2d0682ee41c913b`.
São 61 pacotes e 17.970 arquivos, todos provenientes de archives; não
existe fallback para cópia instalada. O perfil verifica o inventário
completo, o layout ucrt64 e a localização exata de `bin/python.exe`.
O SDK é conferido antes e depois da configuração e ao terminar o build.

O empacotador copia o bundle aceito para outro destino e atualiza somente
os metadados do runtime, o módulo de configuração e seus fingerprints.
Os 14 payloads nativos permanecem os mesmos. O bundle novo tem 1.695
arquivos inventariados. O pacote anterior fica intacto e mantém seu
contrato original quando o perfil novo não está selecionado.

## Execução fora do workspace

O SDK foi restaurado novamente, com verificação das 61 assinaturas contra
o keyring fornecido. Essa verificação conserva a política anterior; não
estabelece uma nova âncora externa de confiança ou revisão de revogação.
Os fontes de configuração são copiados da entrada congelada e conferidos
por hash, sem usar objetos nativos anteriores.

O Python restaurado executa o launcher do bundle; configure/Meson usam
esse mesmo SDK e criam seu venv a partir dele. PATH e variáveis de busca
de compilador/Python são controlados. Bytecode é desativado para conservar
o inventário do SDK. Uma sondagem do próprio processo registra prefixos,
caminhos, módulos Python e módulos PE carregados: os módulos Python ficam
no SDK, e os PE observados não vêm do workspace ou da instalação MSYS2
anterior. Isso é observação desse processo, não rastreamento integral de
todos os acessos dos subprocessos.

A geração conserva o Python 3.12.5 externo já fixado pela receita. Python
3.14/GPG usados para provisionar, o keyring e o sistema operacional ainda
são requisitos de bootstrap. A área upstream de configuração continua
exigindo caminho sem espaços; bundle e saída nativa usam caminhos com
espaços nesta campanha.

Com os archives restaurados pelo fluxo do SDK, a nova composição usa:

```text
python configure_archive_sdk_profile.py --bundle BASE --sdk-descriptor SDK_METADATA/configuration-sdk.json --output BUNDLE
python run_archive_sdk_native.py --bundle BUNDLE --sdk-root SDK/msys64/ucrt64 --source-root FROZEN_CONFIG_SOURCE --generator-python PYTHON312 --output NOVA_CAMPANHA
```

Esses parâmetros continuam sendo entradas explícitas: o script não faz
download, instala pacotes ou descobre silenciosamente outra toolchain.
Comandos executados, cwd, ambiente selecionado e hashes ficam nos recibos.

## Validação

Passaram os dez controles do runtime e os dez controles de integridade
do bundle. A composição recompilou as 722 unidades, com 2.165 dependências
e 2.326 arquivos materializados/gerados, sem objetos nativos anteriores.
Os seis headers, 2.090 descritores de compilação, 287 comandos de geração,
632 saídas e 1.427 grafos de decodificadores foram conferidos contra o
contrato anterior.

O verificador preservou os 203 nomes/ordinais antigos e o lookup opcional
no ordinal 204, além dos 22 imports e do recurso Windows. A religação dos
mesmos objetos com a definição antiga também preservou seus 203 exports.

| Artefato | SHA-256 |
|---|---|
| DLL principal | `8fa9ec1d86fb5f38cc3e6a65ec53f65b9485f8c235603153af34eeebe300b612` |
| DLL com definição legada | `d4f2cf30645e69a85963f581fb6ca9a2a3db2f01ee5f18654b39009f8af7cf3c` |
| Bundle | `a70f0e17aebc4c0069cabc36a9801c8d0df58f4158d61863c644d39180e52725` |

A campanha funcional passou em 706 processos: 96 da API C, 23 dos
wrappers, 432 do Scheduler, 147 do corpus e oito do editor. O editor
conservou 28 épocas e os 14 históricos HAL, com 601 linhas por histórico
digital/analógico e os hashes anteriores. A contagem inclui as referências
e os provedores artificiais usados pelos controles de ABI; não representa
706 processos selecionando a DLL principal nova.

O pacote publicado contém 751 entradas textuais. SHA-256 do ZIP:
`f21788c269c8a8f6215ac02474013a0af43f8eabcd3530695007faececfea546`.

Os controles novos recusam perfil/schema/path/digest diferentes,
descritor alterado, layout errado, Python do antigo venv, entradas
ausentes, arquivo adicional e alteração na biblioteca padrão. A cópia
de teste não altera o SDK aceito. Os controles anteriores do bundle
também verificam corrupção, otimização Python, limites de jobs e destinos
inválidos antes de invocar compiladores.

O replay usa os executáveis de cliente/Core já conferidos por hash.
Compara eventos, registradores, RAM e observadores completos na API C e
no Scheduler; verifica os contratos dos wrappers e os históricos HAL
digitais/analógicos do editor. A superfície VS Code continua simulada.
Não representa rebuild global do Core nem ensaio de throughput.
O corpus anterior conserva somente as normalizações já aprovadas para
o cache TCG de 64 MiB e o contador diagnóstico de retries em idle;
os demais bytes esperados são conferidos sem novas exceções.

Fontes próprios e metadados ficam no
[manifesto](execucao/r02-sdk-runtime-native/manifesto.json). O arquivo
textual exclui binários, corpos de fontes/headers/archives do SDK,
stdout de compiladores, keyrings e telemetria privada do PC.

## Gates restantes

O ganho é compor o provisionamento assinado e a reconstrução ARM com
runtime de configuração independente do workspace. O custo é conferir
o inventário maior e repetir a compilação e a campanha funcional.
Não há medição de ganho de execução nem correção de IRQ100k nesta etapa.

Ainda faltam reconstruir o SDK a partir dos fontes, entregar fontes e
notices correspondentes, completar a política de confiança/bootstrap,
provar fechamento de arquivos/processos e CI limpo, além da distribuição.
Os gates das sete plataformas, fidelidade física, lifecycle terminal,
soak/RSS e velocidades globais CPU/FPGA/CLP/áudio/gráficos permanecem
abertos. Esta entrega não declara a auditoria concluída.
