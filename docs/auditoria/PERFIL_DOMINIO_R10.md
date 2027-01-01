# Perfil do domínio com MMIO — R10

Continuação: o [perfil interno de exceções](PERFIL_EXCECOES_DOMINIO_R10.md)
separa execução, contador, IRQ/NVIC e pilha em 29 fases. Seis novos processos
passaram; diagnóstico sem nova alegação de velocidade.

O piloto sem instrumentação permanece em **1,692973x** / razão 5,102399 sobre
o Core do fixture, conforme [MMIO_DOMINIO_R10.md](MMIO_DOMINIO_R10.md).
Esta etapa identifica o custo restante; não mede novo ganho de velocidade.

Foram compilados dois clientes privados, amostrando uma em 67 ou 61 chamadas.
Seis processos passaram: dois com snapshots/trace comparados ao Core completo,
quatro sem tracing para diagnóstico. O provedor nativo e o Core do produto não
foram alterados. RAM, 17 registradores, contador/clock, snapshot integral e
20.006 acessos MMIO/timestamps permaneceram equivalentes.

## Medianas das médias amostradas

| Fase inclusiva | Aproximadamente |
|---|---:|
| Chamada de execução nativa, incluindo callback de MMIO | **4,94 µs** |
| Escrita MMIO no cliente, incluindo modelo e conclusão | 0,85 µs |
| Eventos dos modelos | 1,05 µs |
| Idle nativo | 0,50 µs |
| IRQ entre slices | 0,41 µs |
| Conclusão do MMIO no dono | 0,45 µs |
| Wakeup do modelo | 0,22 µs |
| Escrita no modelo | 0,21 µs |
| Varredura de deadlines | 0,093 µs |
| IRQ no callback possuído | 0,073 µs |
| Consulta de deadline com cache | 0,022 µs |
| Limite no callback possuído | 0,013 µs |

O desconto do par vazio de timestamps e o mínimo de 32 amostras por processo
evitam reportar custo zero para fases sem cobertura. As fases são aninhadas:
não somar a escrita à execução nativa, nem interpretar a diferença entre médias
amostradas como decomposição exata. A chamada nativa aparece como prioridade
de investigação, mas inclui os callbacks e não é tempo isolado de TCG.

As contagens foram conciliadas com as métricas do domínio: 20.006 escritas,
39.998 mudanças de IRQ entre os dois caminhos, 40.006 varreduras e 20.000 pedidos
de limite nos 200 ms virtuais incluindo aquecimento. O MSVC criou também objetos
TLS vazios nas threads auxiliares. A primeira versão do verificador esperava um
único registro; a final confere que os registros auxiliares têm todos os campos
zerados e seleciona o único dono com trabalho. Nenhum registro com trabalho é
descartado. A tentativa inicial foi preservada.

## Reaproveitamento no projeto

Por orientação do usuário, os ganhos devem ser aplicados também a outras
funcionalidades com condições compatíveis. O novo
[registro transversal](../desempenho/REGISTRO_GANHOS_REUTILIZAVEIS.md), vinculado
ao README e à visão geral, conserva técnicas, resultados, invariantes, limites
e resultados sem vantagem para estudos futuros.

A consulta de horizontes no Scheduler já usa snapshots atômicos, e a fila já
mantém heaps para todos/hard/loud. Isso foi conferido no código antes de tentar
generalizar outro cache; não criar uma segunda otimização sobre uma varredura
que não existe. O reaproveitamento de deadlines nos modelos, por outro lado,
depende de invalidação de suas mutações e deve manter essa condição ao ser
generalizado. O índice registra essa distinção.

Próximo estudo nativo: separar execução/entrada/saída e tratamento de exceções
e IRQ antes de escolher outra mudança no backend. Um executor mantido no dono
pode remover passagens, mas ainda requer evidência funcional e de ganho.
Reserva/rollback do domínio, observadores, SysTick ativo, demais plataformas,
lifecycle e distribuição seguem abertos. A auditoria integral continua ativa.

## Evidência

[Manifesto](execucao/r10-perfil-dominio-v1/manifesto.json) e
[pacote textual](execucao/r10-perfil-dominio-v1/evidencias.zip), 34 entradas.
SHA-256: `0161c49a6593c1e3d8fffd8f20fa6c69a7cded3ffdf7e7fc3ec9ea72fc4fc70c`.
Clientes `client-67-v3` / `client-61-v1`, campanha diagnóstica `profile-v2`.
Sem DLL/OBJ, SDK ou telemetria do PC. Ferramentas:
`owned_domain_profile.hpp`, `build_owned_profile.py`, `test_owned_profile.py` e
`publish_owned_profile.py` em `engine/integration/qemu-static/`.
