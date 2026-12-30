# ZeroFG para Steam Deck a 60 Hz · v0.6.0-deck.11

[Atualizar pelo Decky](README.md#como-atualizar-pelo-decky) · [Pesquisa e referências](PESQUISA-FRAMEGEN.md) · [Diagnósticos no PC](receiver/LEIA-ME.md)

**Tempo do botão até a tela abaixo de 80 ms ainda não confirmado.** As medições abaixo usam uma cena sintética, simulação e um PC. Não há medição do Trails no Steam Deck nesta versão. A 30 FPS o jogo produz um quadro a cada 33,33 ms. A previsão intermediária não inclui uma nova leitura dos controles.

## O que mudou

- O envio do quadro real continua em primeiro lugar. Para testar se a fila está limitando o jogo, a camada exige seis intervalos seguidos de 30,5 a 35,7 ms. Em cada um, uma aquisição bem-sucedida com geração pendente precisa ter esperado pelo menos um quinto do intervalo. Consultas de prazo zero não acionam o teste.
- A próxima previsão viável é omitida uma vez, sem tomar outra imagem e sem acumular dívida. A primeira amostra é descartada. Para registrar recuperação, cada um dos dois intervalos seguintes precisa ficar mais de 3 ms abaixo da referência. A espera para repetir começa em 3 segundos e dobra até 60 se não houver reação. Ocasionalmente uma mudança de cena pode explicar a recuperação. A sondagem custa um quadro gerado quando não há ganho.
- O cálculo de prazo roda em paralelo à decisão. Estima a duração entre o retorno do real e a conclusão observada da previsão pelas últimas dez amostras, a partir de quatro, com um desvio padrão e 0,25 ms de margem. Zera o histórico após inatividade. Conta atrasos, acertos e falsos alertas. Os alertas ficam apenas no diagnóstico. Continuam valendo a proteção anterior contra sobrecarga e o descarte de um prazo já expirado.
- A composição evita trabalho em regiões lentas ou imóveis com uma margem de cinco pixels. A busca densa do motor continua disponível antes da composição. Em particular, a .11 não desliga o fluxo óptico de uma região com base em um pixel imóvel. O refinamento curto da .9 continua em pares estáveis perto de 30.
- O status separa aquisição, espera pelos dois bloqueios de apresentação, duração da chamada sintética e atraso ao enviá-la. Mede aproximadamente uma em oito previsões com quatro timestamps de GPU. As etapas incluem preparação, busca e composição até a saída. Não representam tempos exclusivos de cada shader. A leitura reaproveita a conclusão já aguardada pela camada. Sem suporte ou sem amostras válidas, a análise omite os tempos.
- As faixas de FPS são determinadas pela média de cada janela de status. O receptor relata a parcela de janelas com confirmação de apresentação e fase estável. A medição da fila nessa rotina cobre apresentações da camada, excluindo repasses nativos diretos. A confirmação do driver pode diferir da mudança física de um pixel.

## GPU do PC

[Doze passagens em 1152×720](validacao/radeon-60-v11.csv), ordem .10, .11, .11, .10 por perfil. Foram 420 quadros reais por passagem, analisando 300 centrais. O jogo de teste usou 30 fixos, 30 com oscilação e mudanças entre 30 e 59. A tela simulada foi usada no primeiro e no último perfil. O perfil oscilante ficou sem confirmação de exibição. O ensaio usou uma Radeon RX 7800 XT, uma adaptação Win32 local da camada e timestamps Vulkan. Não inclui Proton, Gamescope, upscale, consumo do Deck ou rotinas do Trails.

| Média das seis passagens por versão | .10 | .11 |
|---|---:|---:|
| FPS enviados | 59,74 | 59,99 |
| Mediana de geração na GPU | 0,1763 ms | 0,1719 ms |
| p95 de retorno do real ao concluir a chamada do driver | 0,1815 ms | 0,1815 ms |
| p95 da chamada na camada | 0,3525 ms | 0,3600 ms |

A diferença de 0,0044 ms na geração é pequena. O p95 da chamada completa subiu 0,0075 ms em média. O primeiro ensaio da .10 acumulou nove intervalos sem atualização simulada, o segundo de 30 fixos não teve nenhum. A dispersão e as duas repetições por cenário não sustentam uma promessa de menor latência.

## Qualidade por região

A cena de 640×360 inclui uma caixa texturizada, seis fios com um pixel de espessura e um traço fixo sobre o movimento. O jogo se move oito pixels por quadro real. Só depois de gerar a previsão, o teste calcula uma imagem independente a meia etapa, 16,67 ms à frente em movimento uniforme. Na inversão, a referência prolonga a última direção conhecida. O teste mede o deslocamento proposto, não a capacidade de adivinhar uma ação futura.

| Região | Pares únicos idênticos | Erro médio .10 | Erro médio .11 |
|---|---:|---:|---:|
| Traço de texto fixo | 21 | 0 | 0 |
| Fios | 20 | 0,7597 | 0,7425 |
| Borda dianteira | 20 | 1,9049 | 1,8743 |
| Fundo revelado | 20 | 4,7265 | 4,6888 |
| Corte de câmera | 1 | 0 | 0 |

Erro absoluto por canal RGB de 0 a 255 na Radeon. O pior par de borda passou de 2,6705 para 2,8295 e o de fios de 1,2111 para 1,3167. Ainda são possíveis rastros e falhas em fontes de baixo contraste. Um corte observado é insuficiente para generalizar. A coleta de imagens usou o relógio de teste oito vezes mais lento para acomodar a cópia dos pixels, separada dos ensaios de tempo. Somente imagens da cena artificial entraram nessa análise.

Para reproduzir, use `python3 bench/reference.py --prepare /tmp/reference.cpp`. Compile a cópia no lugar de `layer/tests/test_game.cpp` com o diretório de testes nos includes, preservando o restante da configuração de testes. Execute com `--motion-test --fps 30 --frames 94 --size 640x360 --no-catch-up`, `ZEROFG_DUMP_PAIR=1`, `ZEROFG_TEST_TIME_SCALE=8`, `ZEROFG_FAKE_HZ=60` e `ZEROFG_DUMP` em pastas separadas. Ative o perfil Deck, Real primeiro e a tela de teste. Use `python3 bench/reference.py --score pasta11 --match pasta10` e inverta os argumentos. O script usa o hash dos dois reais para excluir pares repetidos ou ausentes.

## Simulação

O [replay padrão](validacao/replay-60-v8.csv) e o [de estresse](validacao/stress-60-v8.csv) reproduziram as 240 linhas a 60 Hz da referência deck.8 com os cabeçalhos .10 e .11. Eles exercitam o relógio de saída, sem medir a nova classificação de blocos ou as esperas de aquisição.

[Quarenta e oito casos adicionais](validacao/pressure-60-v11.csv) variam a geração entre 8, 12, 16 e 20 ms. Incluem retorno lento do driver, perda intermitente de confirmação, limite fixo, fila recuperável e transições de 30 a 59 FPS. Cada linha representa 1.800 quadros reais incluindo aquecimento. A coluna `guard` liga a nova lógica, preservando o mesmo agendador.

- Com 30 estáveis e geração de 8, 12 ou 16 ms, foram 59,85 envios/s, incluindo aquecimento, com e sem a nova lógica. Nenhuma sonda foi acionada. Com 20 ms constantes, a proteção de sobrecarga reduziu a saída a 31,45 envios/s nos dois casos.
- Com uma espera de 8,5 ms e um limite fixo a 30, houve cinco sondagens e zero recuperações em um minuto com GPU de 8 ms. A saída passou de 59,85 para 59,77. O modelo recuperável assume por construção que a primeira sonda libera o jogo para 40 FPS. Esse modelo valida o contador e a reação da camada, sem prever os FPS do Trails.
- Com 16 ms de GPU e bloqueios do driver, 238 das 1.549 previsões avaliáveis terminaram depois do prazo. O estimador sinalizou as 238 nesse cenário determinístico. A frequência de erros em jogos precisa ser medida.

Compile com `c++ -std=c++20 -O2 -Ilayer/src bench/pressure.cpp -o /tmp/pressure` e execute `/tmp/pressure`. Para o ensaio anterior, troque `pressure` por `replay` e rode sem argumentos e com `--stress`.

## Integração

A [matriz Linux](validacao/linux-60-v11.csv) passou nos 18 cenários finais em máquina virtual, com Xvfb, Mesa lavapipe, validação Khronos 1.4.370 e relógio de teste. Os 4.048 pares finais não apresentaram inversão da ordem real/previsão nem divergência no cálculo do prazo. Isso não significa que a GPU sempre concluiu o trabalho a tempo. Nas últimas janelas dos 18 casos, houve 401 previsões avaliadas, 35 conclusões tardias identificadas, um falso alarme e nenhum atraso sem aviso.

O CSV conserva as 21 execuções. Dois testes iniciais de recuperação não injetaram o pico porque o simulador esperava um buffer de exatamente dois timestamps. O simulador passou a aceitar dois e quatro, com a mesma carga simulada. As repetições tiveram uma pausa e uma troca de grade cada, terminando em 30 → 60 e 44 → 59,7 FPS. Uma passagem extra a 30 FPS com cache aquecido também terminou em 60. Para reproduzir os totais, use a maior tentativa por cenário.

Em outro ensaio na Radeon, o aplicativo de teste adquiriu a próxima imagem antes de esperar o próximo intervalo. O driver simulado reservou a imagem do gerador e reteve a do jogo por 9 ms. Em 207 quadros reais, o limite fixo a 30 gerou duas sondagens, sem falsa recuperação. Quando o aplicativo foi programado para recuperar 40 FPS após a liberação da fila, a camada registrou uma sondagem e uma recuperação. Bloquear também a imagem do gerador acionou a proteção por falta de imagens. A sondagem exige que a geração esteja funcionando.

Os testes unitários C++, os três testes de regiões, os 72 testes Python no Linux, a verificação de tipos e os 21 testes Node passaram. Foram exercitados os módulos empacotados, com 17 testes de relatórios, e as combinações Deck .10 com receptor .11, Deck .11 com receptor .10 e ambos .11 por TLS local. A transferência detalhada usa lotes limitados a 32 KiB. O pareamento na rede física ainda precisa de teste.

O painel compilado da .10 foi exercitado com uma ponte Decky simulada. A busca manual e a automática pedem confirmação para o ZIP da .11 com o SHA-256 correspondente, conferem novamente o lançamento e impedem a instalação durante o jogo. O teste não executa uma instalação física no Deck.

O [teste portátil Linux](validacao/portatil-60-v11.csv) executou a biblioteca de produção por 36 segundos a 480×270, sem desacelerar o relógio e sem confirmações do monitor físico. A primeira janela incluiu a compilação a frio. Descartando as duas primeiras, as 34 restantes tiveram medianas de 39,1 FPS reais e 60 enviados, com saída de 57 a 60,5, sem pausa ou salto registrado. A mediana dos p95 da chamada na camada foi 0,382 ms. O estimador avaliou 612 previsões, identificou 254 atrasos, deixou passar oito e gerou 50 falsos alarmes. Esse segundo resultado é um motivo para manter os alertas em observação.

O pacote instalado em ambiente limpo atingiu 30 reais e 60 enviados após o aquecimento. O teste de atualização .10 → .11 preservou os perfis e manteve a coleta desligada. Também passaram a exportação de diagnóstico e a desinstalação.

## Comparação no Trails

Use o mesmo trecho em 60 Hz com 1152×720, FSR confirmado, mesma potência e mesma configuração de fila. Compare duas passagens de cada versão, em ordem .10, .11, .11, .10. Separe quedas breves, trechos sustentados perto de 30 e recuperação até 55–59 FPS. Observe textos, bordas, intervalos longos, FPS reais e os [resumos por faixa](receiver/LEIA-ME.md). Para medir a meta de 80 ms, filme o botão e a tela juntos com câmera rápida. A 240 quadros/s cada intervalo corresponde a 4,17 ms. Repita em pontos de ação equivalentes e compare a mediana e o p95. Não some percentis de etapas distintas.
