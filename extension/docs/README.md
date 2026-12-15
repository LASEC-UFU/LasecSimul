# LasecSimul Help Center

Portal de ajuda gerado a partir do catálogo e das definições reais do LasecSimul.

As fichas de componentes usam os campos de ajuda e os metadados das fontes.
A introdução é mantida em [HELP_CENTER_INTRODUCTION.html](HELP_CENTER_INTRODUCTION.html).
O [guia ilustrado de componentes e instalação](../media/help/component-manager/index.html)
acompanha a extensão para consulta offline e também entra na navegação e na
pesquisa do portal. Sua versão Markdown está em
[77-gerenciador-componentes.md](../../docs/77-gerenciador-componentes.md).

Gere o portal com `npm run docs:build`. O resultado estático fica em `site/` e pode ser publicado no GitHub Pages pelo workflow do repositório.

- `npm run docs:capture-components` atualiza as sete capturas da interface em um perfil de demonstração.
- `npm run docs:test-components` verifica o guia offline, as imagens, os links e o layout em telas largas e estreitas.
- [HELP_CENTER_AUTHORING.md](HELP_CENTER_AUTHORING.md) descreve as fontes e a convenção de autoria.
