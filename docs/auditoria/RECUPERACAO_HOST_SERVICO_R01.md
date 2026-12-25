# Recuperação da inicialização do host de serviço

Esta etapa corrige o host real do Core, `CheckedCpuService`, na fronteira
de carregamento/validação/criação. Continua o contrato de
[serviço público](SERVICO_PUBLICO_CORE_R01.md), sem alterar a ABI nativa.
A meta integral da auditoria permanece ativa.

## Defeito e comportamento corrigido

Na implementação anterior, `attempted` estabelecia a thread dona e também
impedia toda a preparação de uma segunda chamada a `start()`. Se a primeira
tentativa não carregasse a DLL, recusasse sua tabela de capacidades ou
recebesse erro de `create` sem handle, a seguinte retornava `-EBUSY` sem
repetir a etapa que faltava. Isso também impedia recuperar uma recusa
transitória de criação, como `-EAGAIN`.

Agora a thread dona continua sendo estabelecida na primeira tentativa,
enquanto a preparação é repetida somente se não existe handle criado.
Uma DLL já carregada é reaproveitada, evitando outra chamada a
`LoadLibraryExW` no mesmo objeto. Não há troca de módulo carregado ou
`FreeLibrary`: registries/TLS nativos ainda exigem o módulo fixado. Uma
falha de carga pode ser repetida quando o arquivo passa a estar disponível
no mesmo caminho. Uma ABI inválida continua recusada enquanto permanecer
inválida; repetir não contorna a validação.

As tabelas opcionais de tempo, sincronização, clock e idle são validadas
em variáveis locais. Somente depois de toda a validação são publicadas
juntas no estado do host. Antes, uma recusa tardia de idle podia deixar
`supportsClock()` verdadeiro após a inicialização falhar. Esse estado
parcial também foi corrigido.

Quando `create` já publicou um handle, um erro de `start` conserva esse
handle. A próxima tentativa chama o mesmo serviço, sem criar outro.
`close` retomável conserva o handle em `-EAGAIN`; sucesso continua sendo
terminal. Chamadas de outra thread permanecem recusadas, inclusive depois
de uma tentativa de carga que falhou. As chamadas de lifecycle continuam
serializadas pelo owner; não foi acrescentada concorrência arbitrária.

## Validação executada

O runner `test_core_service_recovery.py` compilou o host corrigido, a
fixture de falhas, o cliente de recuperação, a versão anterior do host e
o cliente de serviço nativo com GCC e MSVC, em diretórios novos. Compilação
e execução foram sequenciais. A versão anterior é extraída do commit
`31fe4f770cc5ffc1803ab35714640e10fcdc1dac` e identificada por hash.

Passaram 34 processos de fixture, 17 por compilador: nove cenários com um
core e oito com dois. A tabela de clock não é consultada pelo host de dois
cores, por isso esse caso de recusa pertence somente ao plano de um core.
Os cenários cobrem:

- DLL inicialmente ausente e disponível na segunda tentativa;
- flags incompatíveis, função de CPU ausente e tabelas inválidas de tempo,
  sincronização, clock e idle;
- `create` recusado uma vez, sem handle, seguido de nova criação;
- `start` recusado uma vez, com handle, seguido de retry sem recriação.

O cliente verifica contagens de criação/start, recusa do owner estrangeiro,
preservação de outputs, ausência de capacidades parcialmente publicadas,
fechamento retomável e recusa de restart após close terminal. A fixture é
uma DLL controlada da ABI: não executa firmware e não representa hardware.
Sua mudança de modo permite exercitar a recuperação da validação sem
substituir uma DLL já carregada.

Seis execuções com o host anterior detectaram os defeitos esperados:
carga inicialmente recusada, validação tardia e erro de criação, nos dois
compiladores. Duas execuções adicionais confirmaram que o retry de start
com handle criado já funcionava antes e continua funcionando.

Separadamente, os clientes Core recompilados passaram nos 12 processos
nativos: GCC/MSVC × relógios legacy/rational × normal/frontier/exceção de
callback. Foram 65 sessões lógicas em cada processo, 780 no total, com dois
cores, retirada de mapas, gerações, preservação de outputs, owner e
fechamento terminal conferidos pelo cliente existente. A DLL ARM permaneceu
intacta, SHA256
`0982d8b7878fa7846db4bddf9accb8b3f547c20daba804f957ba15c4e0067580`.
Não houve reconstrução do provedor nem do aplicativo Core inteiro nesta
campanha; foram recompilados os fontes necessários aos clientes reais.

## Tentativas preservadas

O primeiro ensaio não compilou a cópia do fonte anterior por faltar o
diretório explícito do header. O segundo recusou a fixture GCC porque ela
dependia de `libwinpthread-1.dll`, e a política de carregamento seguro não
usa o PATH para resolvê-la. O runtime da fixture passou a ser ligado
estaticamente, mantendo a política do produto. Na terceira tentativa, o
GCC aprovou sua matriz, mas o MSVC recusou a redeclaração `dllexport` dos
nomes declarados nos headers da API. A fixture MSVC passou a exportar esses
nomes pelo linker, sem alterar os headers públicos.

A rodada aceita recompilou e repetiu ambas as matrizes após os ajustes;
as execuções parciais não são contadas como resultados dessa rodada. Logs,
metadados e cópias dos scripts/fontes anteriores foram preservados.

## Evidência e limites

O [manifesto](execucao/r01-core-service-recovery/manifesto.json) e o
[arquivo de texto](execucao/r01-core-service-recovery/evidencia-texto.zip)
conservam comandos, logs, fontes próprios e hashes. Não contêm binários,
corpos do SDK/QEMU ou logs privados do computador.

Esta correção permite recuperar a preparação do host antes de um handle
existir. Não demonstra rollback de realização nativa parcial: o serviço
ARM ainda retém e recusa o fechamento de certas falhas posteriores ao
bootstrap. Recriar o serviço depois do shutdown terminal, unload/restart,
falhas nativas por fase, outras ISAs, soak de firmware ativo, distribuição
e desempenho continuam abertos. As 780 sessões são regressão funcional,
não benchmark de velocidade, ganho de RSS ou aceite completo de R01/R10.
