# Handoff para auditoria independente

## Mandato e estado

Revisar criticamente este pacote, não implementar suas recomendações. O usuário quer MCU especializado (Light/LASEC QEMU): F411 Black Pill, ESP32 LX6, S3 LX7, Uno/ATmega328P, Leonardo/32U4, Due/SAM3X e outras variantes AVR definidas. A implementação anterior está pausada. Não retomar limpeza QOM nem reescrever ISA automaticamente.

Base de produto: `65b04f42df89b7951be18130343d487ce2004690`, branch `lqemu`. Snapshot e hashes em `evidencias/estado-referencia.json`; dois estudos não rastreados preservados. Somente esta pasta contém novos artefatos da auditoria. Não há autorização para apagar código com base numa letra E.

Leia [auditoria principal](AUDITORIA_ARQUITETURAL_LQEMU.md), [estado](ESTADO_ATUAL.md), [inventário](INVENTARIO_COMPONENTES.md), [grafo](MAPA_DEPENDENCIAS.md), [desempenho](ANALISE_DESEMPENHO.md), [hardware](MATRIZ_SUPORTE_HARDWARE.md), [alvo](ARQUITETURA_ALVO.md), [roteiro](ROADMAP_CONCLUSAO.md), [decisões](REGISTRO_DECISOES.md) e [testes](PLANO_TESTES_REGRESSAO.md). Refaça conclusões relevantes a partir de fontes; títulos de commits e testes verdes são insuficientes.

## Pontos para contestar prioritariamente

1. **Estratégia C:** pode perpetuar caminhos duplos e custar mais que terminar o runtime atual. Estime o restante real de QOM/Classes/globais antes de aceitar o argumento de custo afundado ou a alternativa de isolamento.
2. **Vida da sessão:** inspecione `arm_runtime.c`, `runtime_roots.c`, qom-live-instances/class-properties e `CheckedCpuSession.cpp`. Identifique precisamente quais estados são terminais, quais podem ser reconstruídos e o que falta para duas sessões. Não presumir que DLL fixada resolve registry selado.
3. **TCG:** preservação recomendada por evidência histórica ARM e custo de ISA, não por medição atual comparando todas as estratégias. Rejeite se novo profiling mostrar outro resultado. AVR permanece em aberto.
4. **F411 primeiro:** é escolha de prioridade do pedido, mas sequência exata e definição de v1 precisam aprovação. Verifique se a infraestrutura atual reduz ou amplia o esforço frente ao reaproveitamento legado.
5. **Fidelidade:** `icount`, instruções e ciclos físicos não são equivalentes. Avalie overflow, budgets, IRQ, DMA, auto-modificação e mudança de clock. Não aceitar somente UART/LED como equivalência de chip.
6. **Proveniência:** tente reconstruir sem q9 e sem objetos pré-existentes. Confira fonte correspondente, licenças, scripts geradores e toolchains. A afirmação “sem dependências” do motor portátil não descreve a DLL integrada.
7. **Falha de build:** reproduza wmain/WinMain no GCC sem corrigir silenciosamente. Os 46 testes não testam esse cliente; classifique alcance e prioridade.
8. **Inventário:** 879 fontes selecionadas e 638 arestas lexicais não são revisão semântica de todos os fontes nem prova de grafo acíclico completo. Arquivos individuais G precisam ser examinados antes de decisões destrutivas.

## Procedimento independente sugerido

- Congelar sua própria revisão e ambiente; verificar que código de produto permanece no commit base.
- Executar coletor com saída separada e comparar fontes/proveniência, preservando a baseline desta auditoria.
- Conferir amostra estratificada de A/B/C/E/G com consumidores reais, símbolos ligados e testes; ampliar para todas as unidades que uma recomendação pretende remover.
- Auditar decisões documentadas contra histórico e resultados; anotar motivos desconhecidos.
- Reproduzir build e pelo menos um firmware nativo por fronteira alterada, se inputs externos estiverem disponíveis. Se faltarem, declarar bloqueio de reconstrução com paths e hashes, sem fabricar passe.
- Apresentar parecer de concordância/divergência por ID A01–A08 e R00–R11, alternativas, novo risco e evidência que mudaria a decisão.

A comparação com hardware físico, compatibilidade completa Xtensa/AVR/SAM/F411, profiling atual, RSS/soak e total das obrigações de distribuição continuam sem prova neste pacote. “Não localizado” é limitação da busca, não conclusão universal de inexistência.

## Entrega esperada da segunda revisão

Relatório separado e assinado por revisão, com tabela: alegação → evidência própria → confirmada/refutada/indeterminada → impacto → recomendação. Deve incluir argumentos contra a própria escolha, critérios de abandono e condições para promover um piloto a versão estável. A implementação só recomeça após revisão e aprovação da estratégia definitiva pelo usuário.
