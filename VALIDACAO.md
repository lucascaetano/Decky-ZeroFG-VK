# ZeroFG no Steam Deck a 60 Hz · v0.6.0-deck.12

**O alvo é 60 FPS com prioridade para o real. Ainda não há medição de botão até a tela no Trails.** A previsão usa dois quadros anteriores e não acrescenta uma nova leitura do controle. Em 30 FPS reais, o jogo recebe um quadro novo a cada 33,3 ms. Na tela de 60 Hz, uma atualização leva 16,7 ms. A fase da leitura de entrada, o tempo do jogo, a fila, o compositor e o painel determinam quanto tempo o jogador espera. Não dá para afirmar que o conjunto fica abaixo de 80 ms.

## O que entrou e como testar

| Mudança em relação à [.11](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.11/VALIDACAO.md) | Critério de verificação |
|---|---|
| Cópias por erro separadas das previsões | Em falha induzida após a aquisição, 180 reais em ordem e 167 repetições. Zero previsões e zero amostras do estimador de custo. |
| Nível intermediário e recuperação da grade | Testes unitários com pressão, folga, espera no driver, telemetria ausente e cancelamento. A troca exige ausência de uso da grade antiga e previsão disponível na nova. Custo de memória e promoção sustentada no Deck ainda precisam de teste. |
| Busca com metade das amostras no primeiro refinamento dos pares curtos | Teste analítico dos 32 pontos, normalização, variação de brilho e segundo passo completo. Comparação de imagens abaixo. |
| Máscara temporal, brilho nas bordas e desempate com cinco pontos | Pares reais idênticos como entrada da cena sintética, inversão de sentido, fios e traço fixo. As verificações unitárias de transparência e sombra usam valores sintéticos. Ainda falta filmar texto semitransparente e giro de câmera no jogo. |
| Relação entre previsão e próximo real | Testes de ordem dos eventos, ausência de aquisição, entrega após atraso, perfis por FPS e validação dos [relatórios](receiver/LEIA-ME.md). Limiar de espera de 2 ms. Nenhum bloqueio de geração baseado apenas nessa associação. |
| Corte antes da busca | A troca de cena mantém o último real. Os passes consultam a decisão na GPU, sem leitura no processador. |
| Dois níveis de luminância por despacho | Comparação do filtro separado e fundido, bordas e reutilização. O primeiro nível permanece separado. |
| Escrita direta em RGBA8 | Em superfície virtual sem janela, 30 de 30 previsões por janela final escritas diretamente. O X11 da VM usou a cópia normal. Suporte do Trails no SteamOS ainda desconhecido. |
| Cache local de pipelines | Driver simulado verificou criação, gravação e rejeição de dados inválidos. Na VM o Mesa não gerou arquivo reutilizável. Nenhum ganho de inicialização presumido. |
| Menu do Steam | Vinte ciclos com eventos simulados e teste do xprop no Xvfb. Com sinal de menu na camada, 360 reais em ordem, saída 60 → 30 → 60 e retomada após expiração. |
| Tempo de fila opcional | Testes de negociação, IDs, domínio de relógio e fila limitada com funções Vulkan simuladas. Não houve confirmação de suporte a `VK_EXT_present_timing` no aparelho. |

As otimizações de busca dependem do caminho de GPU compatível. A variante anterior pode ser usada na compilação com `ZFG_DECK_NO_CHECKER`, `ZFG_DECK_NO_EARLY_CUT` ou `ZFG_DECK_NO_FUSION` em `df_context.cc`. A criação de pipelines possui recuo para o caminho comum. A [pesquisa que motivou a versão](PESQUISA-FRAMEGEN-11.md) detalha as fontes.

## Custo na GPU do PC

[Doze passagens a 1152×720](validacao/radeon-60-v12.csv) em uma Radeon RX 7800 XT, com adaptação de teste Win32 do aplicativo e da camada Vulkan. Para cada carga, a ordem foi .11, .12, .12, .11. Cada passagem teve 420 quadros reais e 300 analisados. Somente as cenas de 30 fixos e de transições entre 30 e 59 tiveram confirmação de tela simulada. A cena oscilante a 30 ficou sem essa confirmação. Todos os números da tabela são médias de duas passagens por versão.

| Carga | Versão | Envios/s | Mediana GPU (ms) | p95 da camada (ms) | p95 entre envios (ms) |
|---|---|---:|---:|---:|---:|
| 30 fixos | .11 | 59,999 | 0,17140 | 0,422 | 17,712 |
| 30 fixos | .12 | 60,009 | 0,16685 | 0,398 | 17,604 |
| 30 com oscilação | .11 | 59,998 | 0,17155 | 0,400 | 18,114 |
| 30 com oscilação | .12 | 60,000 | 0,16550 | 0,364 | 18,379 |
| 30 a 59 | .11 | 58,955 | 0,17175 | 0,450 | 20,569 |
| 30 a 59 | .12 | 59,477 | 0,16460 | 0,416 | 20,200 |

O analisador rejeitou a primeira coleta da última passagem .11 por encontrar um arquivo de cancelamento de uma execução anterior. A passagem foi repetida em uma pasta nova. Não houve alteração no teste de sequência.

As pequenas diferenças de GPU e de envio ao driver não demonstram menor latência física. Com 30 fixos, o p95 de entrada na camada até a tela **simulada** variou de 11,33 a 19,54 ms na .11 e de 19,59 a 20,31 ms na .12. O resultado depende da fase do relógio. Não inclui a leitura do botão, a simulação do jogo, o render do Trails, o Proton, o Gamescope, o upscale ou o painel do Deck.

## Qualidade por região

A [cena de referência](bench/reference.py) de 640×360 avança oito pixels por quadro. A referência prolonga a última direção conhecida por meia etapa. Para reduzir o efeito da captura, o relógio de teste foi desacelerado oito vezes. A comparação usa apenas pares únicos de entrada comuns. Os valores representam erro absoluto médio por canal de 0 a 255, seguido do pior erro médio de um par.

| Região | Pares | .11 média / pior | .12 média / pior |
|---|---:|---:|---:|
| Traço fixo | 21 | 0 / 0 | 0 / 0 |
| Fios | 20 | 0,7953 / 1,2111 | 0,7183 / 1,2611 |
| Contorno dianteiro | 20 | 1,8871 / 2,7178 | 1,9400 / 2,8314 |
| Fundo revelado | 20 | 4,7235 / 6,3068 | 4,7670 / 6,2197 |
| Corte | 1 | 0 / 0 | 0 / 0 |

O primeiro protótipo prendia a borda traseira de superfícies uniformes. O erro médio no fundo revelado chegava a 79,37. A correção exige contraste local persistente para a máscara influenciar a cor. A .12 final preservou o traço e o corte, melhorou a média dos fios e piorou ligeiramente a média do contorno e do fundo. Na variante de controle sem amostragem alternada, o pior contorno teve erro 3,3220 e o pior fundo 6,8939. A versão publicada mantém a amostragem alternada.

## Cadência e integração

- O [replay](bench/replay.cpp) reproduziu as 120 linhas da versão deck.8 tanto no [ensaio padrão](validacao/replay-60-v8.csv) quanto no [estresse](validacao/stress-60-v8.csv). Os [48 casos de pressão](validacao/pressure-60-v11.csv) também permanecem iguais aos da .11. Eles conferem a política de cadência, não o custo dos shaders.
- Unidades C++ e 11 cenários simulados de criação de dispositivo passaram. O script de compilação reproduziu os sete cabeçalhos de shader e o link dos mesmos objetos gerou os mesmos binários. A biblioteca Linux x86-64 de produção tem SHA-256 `92078907d6abc2dfb799e50add69e9a899d4b97d70055c94807322f96943b6a0`.
- O Linux passou em 79 testes Python do plugin. Dez verificações de movimento e busca, 21 testes Node e a verificação de tipos passaram. O teste local TLS validou o esquema 3 e as projeções 2 e 1. O receptor empacotado também foi testado.
- A instalação do ZIP em usuário comum e a atualização .11 → .12 na VM preservaram dois perfis, DXVK, upscale automático e coleta desligada. O painel compilado da .11, em uma ponte Decky simulada, verificou a versão e o hash, bloqueou o pedido durante a partida e solicitou confirmação com o jogo fechado. A instalação no Deck físico depende da confirmação do usuário.

### Linux virtualizado

A [matriz final](validacao/linux-60-v12.csv) passou nos oito cenários com 1.686 pares verificados em Debian, Xvfb, lavapipe e validação Khronos 1.4.370. Foram dois segundos de máquina por segundo simulado. No teste de inversão, as duas bordas avançaram quatro pixels para um movimento de oito pixels e recuaram quatro na volta. No teste de produção a 30 FPS, sete janelas finais seguidas ficaram em 60 envios/s.

O [teste portátil da .12](validacao/portatil-60-v12.csv) com o ZIP final durou 36 segundos a 480×270 com FPS variáveis, sem desacelerar o relógio. Abaixo estão as 33 janelas após as duas primeiras de aquecimento. A mesma VM executou os controles da .11. Os tempos mostram a mediana dos p95 por janela, considerando só aquelas com amostras de etapa para a busca.

| Versão | Mediana reais → envios/s | Camada | Busca | Pausas por GPU | Extras pulados |
|---|---:|---:|---:|---:|---:|
| [.11 A](validacao/controle-11a-v12.csv) | 39,2 → 60 | 0,467 ms | 7,168 ms | 1 | 1 |
| [.11 B](validacao/controle-11b-v12.csv) | 39,2 → 60 | 0,469 ms | 10,894 ms | 1 | 4 |
| .12 | 39,2 → 60 | 0,477 ms | 8,265 ms | 1 | 2 |

A .12 registrou 1.271 reais diretos e 567 previsões. Dessas, 195 selecionaram o refinamento intermediário e 45 o curto. A camada vinculou 341 previsões atrasadas e 225 no prazo à próxima aquisição e ao envio do real seguinte. Nenhuma dessas aquisições atingiu 2 ms. Os resultados não justificam cortar previsões apenas por atraso no prazo interno. A variação entre os controles é grande demais para concluir que a busca ficou mais rápida na VM. Estes resultados não medem consumo ou desempenho da APU.

## Comparação no Trails

Use o mesmo percurso a 60 Hz, em 1152×720, com FSR confirmado e as mesmas opções de potência e fila. Compare .11, .12, .12 e .11. Separe trechos sustentados em 30, transições por 33–40 e recuperação para 55–59. Confira texto e bordas com a câmera em movimento. Se optar pelos relatórios, observe `diagnostics.sequence` na faixa `28to33` e compare quantidades de pares, espera e tempos do real seguinte.

Para avaliar os 80 ms, filme o botão e a região de resposta da tela juntos. A 240 quadros por segundo, cada intervalo equivale a 4,17 ms. Repita a mesma ação, separe a mediana e o p95 e anote os FPS reais. Uma média abaixo do alvo pode esconder atrasos maiores em algumas ações.
