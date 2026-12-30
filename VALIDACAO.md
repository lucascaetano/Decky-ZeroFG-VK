# ZeroFG para Steam Deck · v0.6.0-deck.10

[Relatórios por jogo](README.md#relatórios-locais-por-jogo) · [Guia do receptor](receiver/LEIA-ME.md) · [Medições de desempenho da .9](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.9/VALIDACAO.md)

A .10 mantém a biblioteca Vulkan e a cena portátil da .9, verificadas pelo SHA-256. A novidade é a coleta opcional de desempenho no backend Python do Decky e a análise local no PC. Nenhuma rotina de rede foi adicionada ao processo do jogo.

## Testes executados

- Debian 13.8 em máquina virtual com Python 3.13.5 e OpenSSL 3.5.10. Os 70 testes Python passaram. A detecção da interface de rede identificou o endereço e o prefixo da placa virtual. As conexões TLS dos testes ficaram em loopback.
- Windows com Python 3.15. Os 15 testes do agregador, da análise e do transporte passaram. Houve testes de pareamento, autenticação do PC errado, credencial inválida, confirmação de gravação, entrega repetida, retomada de fila, limite de retenção, cancelamento e exclusão. Os testes usam dados sintéticos.
- O painel passou na verificação de tipos e nos 21 testes Node. Com o JavaScript compilado, APIs simuladas e prévias em duas larguras, foram verificados em português e inglês o pareamento, o cancelamento, a confirmação do código, a ativação individual, a desativação e a confirmação para limpar a fila.
- O painel da .9 foi exercitado com o pedido de atualização da .10 e uma ponte Decky simulada. A busca automática e a manual solicitaram a confirmação com a URL, versão e hash do ZIP do plugin. O pedido foi bloqueado com jogo aberto. A .10 não sugeriu reinstalar a si mesma.
- Os três ZIPs foram reconstruídos e conferidos. O receptor leva apenas os arquivos previstos em [package_receiver.py](scripts/package_receiver.py). Certificados, credenciais, pareamentos e relatórios de usuários não são incluídos.

## Transferência dos pacotes finais

Com os dois pacotes extraídos em uma pasta temporária, a API simulada do Decky autorizou um jogo e manteve outro desligado. O teste usou TLS real em loopback. Foram processadas 750 amostras sintéticas de 30, 31, 37, 48 e 59 FPS. O PC recebeu cinco relatórios em dois lotes, de quatro e um. Após confirmação, a fila ficou vazia. O resumo identificou as 300 amostras de 28 a menos de 33 FPS. Foram inseridos campos livres no status para verificar sua exclusão.

Nessa execução no PC, a mediana da chamada de amostragem foi de 49,3 µs e o p95 foi de 61,0 µs. O maior valor, incluindo as gravações do lote, foi de 1,40 ms. A medição cobre a leitura do horário de modificação, a agregação e, a cada 150 amostras, a persistência da fila. Exclui a coleta anterior de potência e status e o transporte em outra thread. Não estima o custo na APU do Deck. O teste usou amostras aceleradas, sem aguardar cinco minutos por lote.

## Como interpretar os dados

Nos relatórios, `stats` organiza as medidas gerais. `by_fps` mostra faixas de FPS reais. O resumo no PC inclui `profiles` e `near_30`. Se um ajuste variou no período, o perfil pode aparecer como `mixed`. Para comparar duas configurações, mantenha só o jogo de teste autorizado e feche o jogo antes de trocar de ajuste.

A mediana das medianas atribui peso igual a cada relatório. O maior p95 indica o pior p95 entre relatórios. Os tempos internos já podem ser p95 da janela observada pela camada. Somar percentis não produz latência de botão até a tela. Tempos de exibição indisponíveis são omitidos. As contagens de pulos e previsões representam janelas observadas e podem não incluir todos os quadros da partida.

**Ainda não testado em hardware físico**. Faltam a navegação real pelo Decky, a comunicação Deck–PC pelo roteador, a carga adicional no aparelho e as medições de botão até a tela no Trails. A meta de 80 ms continua sem confirmação.

## Reproduzir

Use Python 3.11 ou superior e OpenSSL 3 para os novos testes. Na raiz do projeto em Linux, execute `python3 -m unittest discover tests`. Os testes TLS usam endereços de loopback e chaves temporárias. Para conferir o painel, rode `npm run check` e `npm test`. O receptor opcional é gerado com `python3 scripts/package_receiver.py`.
