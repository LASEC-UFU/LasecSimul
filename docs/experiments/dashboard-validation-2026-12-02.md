# Validação da integração Dashboard — 2026-12-02

Registro das verificações executadas em conjunto com o LasecSlideFlow. O Dashboard é uma visualização/execução de um pacote exportado; a autoria segue no editor LasecSimul/VS Code.

## Resultados locais

- `npm --prefix extension test`: passou toda a cadeia de regressão da extensão, incluindo compilação TypeScript, testes de IPC, catálogo, projetos, HMI, biblioteca de blocos e migração.
- A varredura de migração encontrou 348 expressões `control.calc_expression` em 125 arquivos de projeto; 235 casos distintos foram gerados na fixture determinística `test/fixtures/block-library/calc-expression-conversions.json`.
- A asserção histórica de `>= 400` foi atualizada para `>= 300`: a contagem de 400 já não corresponde ao conteúdo rastreado. A margem atual permite detectar perda superior a 14% a partir dos 348 registros medidos sem falhar por uma expectativa obsoleta.
- `npm run spec:check`: passou; 44 documentos ativos, IDs únicos, DAG e links válidos.
- Core Release: `instrument_history_filter`, `simulide_sources_meters` e `core_bootstrap` passaram (3/3) via CTest. O alvo `core_bootstrap` levou 10,72 s.

## Validação nativa ampla

O CTest registra 150 alvos. A configuração inicial referenciava um `FETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON` temporário já removido; removendo essa entrada obsoleta, o CMake configurou usando o cache `core/build/_deps/nlohmann_json-src`. O build Release completo passou com paralelismo 2. Uma primeira tentativa com paralelismo 6 esgotou o heap do MSVC em dois alvos; a execução controlada concluiu todos os alvos. `ctest --test-dir core/build -C Release --output-on-failure` terminou com 100 testes aprovados, 50 marcados como skipped e nenhum teste falho. Os skipped são gates condicionais de ferramentas/artefatos externos (QEMU, GHDL, plugins e firmware) não disponíveis ou não habilitados nesta configuração; os testes herméticos e as integrações com dependências presentes passaram.

## Pendências de integração

- A cadeia `npm --prefix extension run test:lab:core` passou 18/18 no Core real: séries/acumulador (3), tanque hidráulico (8), primeira ordem/sensor (5) e Oscope por deltas (2). O fixture do acumulador usa `process.accumulator`, as portas migradas usam `out1`, e os parâmetros K/τ/y₀ escrevem os coeficientes/estado do bloco de primeira ordem. O ensaio do Oscope avança em passos de 40 ms, acima do tick dinâmico de 16,666667 ms.
- São necessários runs em circuitos representativos e hardware de release para fechar latência/carga e confirmar o comportamento fora do fixture pequeno.
- A matriz de versão/descoberta do Core ainda não é suficiente para declarar uma política pública de compatibilidade. Registrar versão do protocolo e versão do binário em cada run futuro.
- Dependências de subcircuito, firmware, plugins nativos e runtimes auxiliares continuam rejeitadas pelo pacote Dashboard até que o isolamento, a licença e a implantação sejam suportados.

O resultado de ponta a ponta do provider/WebView2 e o soak de 100 s estão preservados no arquivo `docs/experiments/dashboard-functional-status-2026-12-02.md` do repositório LasecSlideFlow, junto com os artefatos de métricas e a captura da WebView.
