# 71 — Paleta de componentes demora a aparecer: medição e correção (2026-12-11)

**Classificação:** diagnóstico medido + correção implementada.

**Pedido:** num notebook com a v0.0.125, a aba do LasecSimul ficava vários segundos em branco (só a linha azul de
progresso) antes de mostrar os componentes. Pedido seguinte: abrir primeiro só a aba visível e carregar o resto
devagar, em segundo plano.

## 1. Resumo

A espera tem duas partes, e só uma é do LasecSimul:

| Parte | No notebook medido | Dá para corrigir aqui? |
|---|---|---|
| O VS Code ativando as outras extensões antes de chegar a vez do LasecSimul | 13 a 20 s (68 s numa sessão) | Não: depende de quantas extensões estão ativas |
| O próprio LasecSimul, do clique à lista na tela | 5 a 9,5 s (16,8 s com arquivos recém-copiados) | **Sim: é o que este documento corrige** |

Resultado medido com o instalador de verdade, limitado a 2 núcleos (§4):

| Do clique à lista | v0.0.125 | Agora |
|---|---|---|
| Primeira abertura num perfil novo | 4,0 e 4,2 s | 1,9 e 2,8 s |
| Aberturas seguintes | 3,4 e 3,2 s | 1,3 e 1,8 s |
| Extensão vazia, só para comparar (o mínimo possível) | — | 0,95 a 1,1 s |

## 2. O notebook medido

Intel i7-7500U (2 núcleos, 4 threads), 19,9 GB de RAM, SSD SATA, Windows 11 com Defender, VS Code 1.150 e
**130 extensões instaladas**. A CPU estava em 100% durante a medição.

- **Fila de extensões.** O VS Code roda todas as extensões numa thread só. Nos registros das sessões reais, cerca
  de 25 a 30 extensões são ativadas antes do LasecSimul (GitLens, Dart/Flutter, C# Dev Kit, Copilot, entre
  outras), e o VS Code registrou várias vezes que essa thread parou de responder, até por 132 s.
- **O LasecSimul sozinho**, num perfil sem as outras extensões: 9,4, 9,5 e 5,1 s. São cerca de 1,8 s carregando o
  código, 1,6 s ativando e ~6 s enviando e desenhando a lista.
- **Antivírus.** Arquivo gravado por outro programa é examinado na primeira leitura: 200 arquivos levaram 2815 ms
  na primeira vez e 25 ms na segunda. Vale para cópias manuais e, em menor grau, logo após instalar.

## 3. Causas e correções

| Causa | Correção |
|---|---|
| A paleta recebia o catálogo completo, com os desenhos em base64 e os esquemas de propriedades: **11,6 MB, três vezes** por abertura | Recebe só nome, pasta, ícone e estado: **~82 KB**, e só de novo quando algo mudou ([paletteEntries.ts](../extension/src/ui/views/paletteEntries.ts)) |
| A lista esperava o catálogo ser montado (três vezes) | A lista da última sessão fica guardada e aparece na hora. O catálogo é lido **uma vez**, depois |
| 355 ícones, 20,9 MB; a foto do CLP sozinha tinha 5,6 MB | Miniaturas de 64 px para os 27 ícones pesados (138 KB no total), geradas no empacotamento |
| Os ícones de todas as abas eram carregados juntos | Só a aba aberta é montada, e cada ícone só é lido quando a pasta dele aparece |
| O Core e a extensão Python subiam junto com a paleta e disputavam CPU e disco | Só sobem depois de a paleta aparecer (no máximo 5 s depois) |
| O código da extensão eram 223 arquivos, cada um aberto e examinado | No pacote publicado é um arquivo só, `out/extension.bundle.js` |
| Milhares de `existsSync` e `realpath` para achar ícones e conferir dispositivos | Cada pasta é listada uma vez, e o `realpath` é reaproveitado |

**Ordem da abertura agora:**

1. A extensão é ativada sem ler o catálogo.
2. A paleta aparece com a lista guardada, só na aba aberta.
3. O Core sobe e, ao mesmo tempo, o catálogo é lido.
4. Se o catálogo trouxe novidade (componente novo, biblioteca removida), a lista é atualizada sem fechar as pastas
   abertas nem mexer na rolagem.

Clicar num componente antes do passo 4 funciona: o clique faz o catálogo ser lido na hora.

### Pontos de atenção para quem mexer aqui

- `state.schematicState` é preparado sob demanda (`deferSchematicState`). Ler esse campo durante a ativação traz a
  leitura do catálogo de volta para antes da paleta.
- Mudar `webview.options` recarrega a webview inteira. O provedor só troca as pastas permitidas quando elas mudam.
- No pacote, `__dirname` é sempre `out/`. Para achar arquivos da extensão, usar `extensionRoot()`.
- A lista guardada fica em `globalStorage/palette-snapshot.json`. Os subsistemas do projeto aberto não entram nela,
  e ela é ignorada se o idioma mudar.
- Se o Core não conectar (limite de 20 s), o cliente é descartado e o próximo Run tenta de novo.

## 4. Como foi medido

- **Do clique à lista:** VS Code 1.149 controlado por CDP, com o processo limitado a 2 núcleos, o VSIX instalado e
  um perfil novo. O tempo vai do clique no ícone do LasecSimul até as abas da paleta existirem.
- **No notebook:** um script só de leitura, que também extraiu os tempos dos registros do VS Code.
- **O servidor de testes é mais rápido que o notebook** mesmo com 2 núcleos (3,2 a 4,2 s contra 5 a 9,5 s na
  v0.0.125). O ganho no notebook **ainda não foi medido** com a versão nova.

Conferido também no VSIX instalado: projeto aberto com duplo clique, as 4 abas sem nenhum ícone quebrado, inserção
de componente logo após abrir e as pastas abertas preservadas (27 de 27).

## 5. O que o usuário pode fazer pela fila de extensões

- Criar um **perfil do VS Code** só para o LasecSimul (Arquivo → Preferências → Perfis), com as extensões que a aula
  usa: LasecSimul, Python e C/C++, por exemplo. As demais continuam disponíveis no perfil normal.
- Para ver quem pesa: `Ctrl+Shift+P` → "Developer: Show Running Extensions".

## 6. Abas sem espera: ícones numa fila (2026-12-15)

**Problema.** Na v0.0.132, só a primeira aba aparecia completa. Os ícones usavam `loading="lazy"`, e dentro da
webview do VS Code o navegador não carregava nem os que estavam na tela. Medido num VS Code isolado, controlado por
CDP: 60 s depois do clique, a aba Analógico mostrava 6 de 30 ícones, e a Controle 8 de 49. Além disso, cada troca
de aba montava a lista de novo.

**Correção** ([paletteIconQueue.ts](../extension/src/ui/webview/paletteIconQueue.ts) e
[palette.ts](../extension/src/ui/webview/palette.ts)):

- Cada aba é montada uma vez e fica guardada. Trocar de aba só mostra a outra, com a rolagem e as pastas como
  estavam.
- Os ícones são pedidos por uma fila, no máximo 4 de cada vez. A aba na tela vem primeiro: antes os ícones visíveis,
  depois os das pastas fechadas.
- Quando a aba na tela termina, a fila passa sozinha para as abas seguintes, sem esperar clique.
- Se outra aba é escolhida no meio do carregamento, a que estava carregando para. Ela continua do mesmo ponto quando
  a escolhida termina.
- Uma pasta aberta passa os ícones dela para o começo da fila da aba.
- Cada ícone é pedido uma vez. Quem aparece em mais de uma aba, ou na busca, usa o que já veio.

**Medido** no mesmo VS Code isolado, clicando nas abas logo depois de a primeira carregar:

| | Aba inicial | Cada aba seguinte, após o clique |
|---|---|---|
| v0.0.132 | 6 de 30 ícones em 60 s | 8 de 49 em 60 s (Controle) |
| Fila | completa em 3,8–4,5 s | completa em 0,0–0,4 s |

**Testes:** `paletteIconQueue.test.ts` cobre a ordem da fila, a interrupção e a volta, a promoção de pastas e os
pedidos sem repetição. `test/e2e/palette-tabs-loading.cjs` roda a `palette.js` real num navegador, com cada ícone
atrasado em 400 ms, e troca de aba no meio do carregamento.
