# ZeroFG .13 no Steam Deck a 60 Hz

**Versão experimental para teste.** O [plano da .13](PLANO-0.6.0-deck.13.md) definiu metas para jogos compatíveis. A geração usa no máximo um extra por real. Com 26 reais o teto é 52 envios/s. A 30 reais o jogo ainda produz um quadro a cada 33,33 ms. Os extras não leem o controle de novo. Sem filmar o botão e a tela no aparelho, não é possível afirmar que a latência fica abaixo de 80 ms.

## O que mudou em relação à [.12](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.12/VALIDACAO.md)

- **Ritmo.** Em uma queda rápida, o agendador conserva a fase confirmada se os oito intervalos ainda forem válidos. Na primeira mudança evita alinhar o extra pelo ritmo antigo e limita a expansão da previsão. O segundo intervalo confirma a mudança. Mantém o estimador de tendência nas rampas e o caminho conservador sem confirmação. Continua descartando previsões vencidas antes de reservar a imagem.
- **Recuperação.** Duas amostras em três entre 16 e menos de 19,5 ms de GPU permitem preparar uma grade menor em segundo plano. A troca exige compatibilidade, previsão disponível e término do trabalho anterior. Após três excessos leves com folga para o próximo real, a primeira tentativa de retomar exige dois a quatro reais a um ritmo seguro. A tentativa tem intervalo mínimo de três segundos. Se falhar logo, cumpre o saldo da pausa original. Falhas de fila, driver e GPU severa mantêm os recuos de segurança.
- **Busca de movimento.** O motor usa timestamps concluídos para reconhecer pressão e compara o custo recente depois do real com o prazo disponível. Não soma o tempo de GPU duas vezes. Em pares estáveis sob pressão, pode pedir dois passos perto de 33–39 reais. O motor verifica a continuidade. Em pares espaçados usa no mínimo três passos com o movimento grosseiro do próprio par, somente com histórico suficiente. O primeiro par e os caminhos sem os requisitos mantêm a busca completa. A .13 distingue pedido e limite realmente gravado nos comandos. Esse limite não comprova quantas iterações cada bloco executou no shader.
- **Upscale.** O FSR automático tolera um incidente curto de fila ou imagem se já estiver sob controle do plugin. Continua cedendo à escolha manual. O aprendizado vale para a sessão da cadeia de imagens. Não há gravação de perfis aprendidos nem troca automática de TDP ou resolução em jogo.
- **Medição.** Um histograma fixo de 250 µs acompanha os intervalos entre envios úteis. Acima de 128 ms, o último grupo usa o máximo da janela. Pausas superiores a um segundo reiniciam essa medição, e o histórico de movimento continua expirando antes. As janelas com menu são excluídas. A [documentação do receptor](receiver/LEIA-ME.md) explica os limites da amostragem e do formato 4. As confirmações dos reais não medem a taxa de exibição dos extras.

## Agendador a 60 Hz

Comparação determinística, sem renderização. Cada linha combina seis configurações e 16 fases de tela por configuração. Cada fase usa 1.800 reais, com 300 de aquecimento. Percentual calculado pela soma dos segundos completos com 59 a 61 envios, dividida pela soma dos segundos completos. Vazios são intervalos simulados de 60 Hz sem um envio novo. Não há cópias por erro nesse modelo.

| Cenário | Janelas .12 | Janelas .13 | Vazios .12 | Vazios .13 |
|---|---:|---:|---:|---:|
| 30 fixos, carga normal, com confirmações | 100% | 100% | 0 | 0 |
| 30 fixos, estresse, com confirmações | 99,91% | 99,91% | 24 | 24 |
| Patamares, carga normal, com confirmações | 96,76% | 99,05% | 543 | 357 |
| Patamares, estresse, com confirmações | 74,04% | 95,66% | 3.141 | 1.001 |
| Rampa, estresse, com confirmações | 98,07% | 98,10% | 384 | 384 |
| Patamares, estresse, sem confirmações | 81,76% | 81,76% | 1.912 | 1.912 |
| Patamares inéditos, confirmações intermitentes | 88,55% | 91,21% | 1.795 | 1.504 |
| Rampa inédita, confirmações intermitentes | 92,62% | 92,62% | 1.225 | 1.227 |

No estresse por patamares com confirmação, a média das seis taxas de lacunas acima de 25 ms caiu de 224,43 para 193,21 por minuto, queda de **13,9%**, aquém dos 25% propostos. Acima de 33,3 ms, passou de 12,25 para 5,79 por minuto. A camada e o teste de recuperação usam o corte de 33,333333 ms. A meta de 95% ainda falha nos patamares sem confirmação e em sequências inéditas com confirmações intermitentes. Não houve retenção deliberada de reais nos replays. Isso não exclui atrasos do driver.

A média dos p95 entre entrada do real na camada e exibição simulada caiu de 29,761 para 25,242 ms nesse estresse. Em carga normal por patamares com confirmação subiu de 22,624 para 23,308 ms. A maior piora individual foi de 2,168 ms em estresse. Esse indicador começa depois da simulação do jogo. O deslocamento opcional do extra em até 1 ms ficou desligado porque, no mesmo estresse, manteve 1.001 vazios e aumentou o desvio quadrático médio dos intervalos de 4,287 para 4,338 ms.

Consulte [janelas completas](validacao/windows-60-v13.csv), [cenários regulares](validacao/replay-60-v13.csv), [estresse](validacao/stress-60-v13.csv) e [variantes isoladas de fase](validacao/phase-60-v13.csv). Em `windows`, use `input=-2` para patamares, `0` para rampa e `-1` para oscilação. `holdout=1` altera os patamares, a variação temporal e os cortes do compositor. Com `feedback=1`, interrompe as confirmações em 49 de cada 170 reais.

## Pressão, falhas e recuperação

[Quinze pares de cenários simulados](validacao/recovery-60-v13.csv) com dois segundos de aquecimento e oito medidos, sem confirmação do compositor. Os custos de cada grade e o tempo de construção são hipóteses explícitas. Nenhum ganho é atribuído à busca curta. Após a volta da carga normal, o teste mede o primeiro extra e três janelas consecutivas de 250 ms com ao menos 14 envios úteis por janela. Na camada em execução o relógio de recuperação começa ao sair da pausa porque o custo da cena durante a pausa é desconhecido.

| Cenário | Envios úteis .12 → .13 | Pausa em ms | Recuperação em ms |
|---|---:|---:|---:|
| 8 → 18 → 8 ms, quatro reais de pico, construção de 20 ms | 449 → 478 | 1.000 → 33 | 1.750 → 750 |
| Mesmo pico, construção de 120 ms | 449 → 477 | 1.000 → 33 | 1.750 → 1.000 |
| Um segundo de pico, sem ganho na grade menor | 449 → 452 | 1.000 → 833 | 1.000 → 1.000 |
| 20 ms contínuos, sem ganho | 255 → 255 | 7.366 → 7.366 | Sem alívio da carga |
| Bloqueio no driver | 444 → 444 | 966 → 966 | 1.000 → 1.000 |
| 59 → 30 → 26 → 30 → 59 | 458 → 458 | 0 → 0 | 750 → 750 |

No primeiro caso o primeiro extra passou de 1.016 para 50 ms após a normalização e as lacunas acima de 25 ms de 31 para 2. Em nenhum dos 15 cenários houve menos envios úteis, mais lacunas ou mais tempo em pausa. Falta de memória e recusa da grade menor foram simuladas separadamente. `-1` nos campos de retorno indica que não houve recuperação observável até o fim. A simulação não reproduz o custo real de duas grades na GPU do Deck.

Para repetir, compile `bench/replay.cpp` e `bench/pressure.cpp` com C++20 e `-Ilayer/src`, uma vez com `-DZFGL_DECK12_PACING` e outra sem a definição. Use `--windows`, `--stress` ou nenhum argumento no replay, e `--recovery` no teste de pressão. A compilação de controle reproduziu as 600 linhas de agendamento da .12 e os 48 casos originais de pressão. Para reverter o plugin no aparelho, use o [ZIP da .12](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.12/Decky-ZeroFG-VK-v0.6.0-deck.12.zip) com o jogo fechado.

## Linux e Vulkan

As bibliotecas e a cena da .12 foram recompiladas com os mesmos hashes da publicação de controle. Para a .13, a cena de produção mantém o hash anterior. Os três pacotes foram gerados duas vezes com resultados idênticos. Os dois ZIPs destinados ao Deck carregam a mesma biblioteca x86-64 de produção, SHA-256 `df43bcd37ea1578e0063ba0b2fd055287740a6cf96a124df7bdbad02e72b5710`. A versão de depuração inclui recursos de teste que o empacotador rejeita.

[Quatro passagens pelo teste portátil](validacao/portatil-60-v13.csv) em Debian 13 virtualizado, Xvfb e lavapipe por software. Cada passagem usou `python3 medir.py --variar --size 480x270 --segundos 36`. As duas primeiras amostras de cada passagem estão no arquivo e foram excluídas do cálculo. A comparação entre versões usa a taxa original de envios ao driver. A .13 também permite excluir cópias por erro e conferir os intervalos.

| Ordem | Versão | Média de reais/s | Janelas de 59 a 61 envios/s | Mínimo de envios/s | Mediana do p95 para enviar o real | Mediana do p95 da camada |
|---:|---|---:|---:|---:|---:|---:|
| 1 | .12 | 42,055 | 32/33 | 58,5 | 0,15 ms | 0,45 ms |
| 2 | .13 | 42,052 | 33/33 | 59,0 | 0,15 ms | 0,41 ms |
| 3 | .13 | 42,045 | 32/33 | 58,6 | 0,15 ms | 0,43 ms |
| 4 | .12 | 42,042 | 32/33 | 58,7 | 0,14 ms | 0,39 ms |

A mediana de envios foi 60 nas quatro passagens. A diferença de uma janela entre versões é pequena demais para atribuir ganho à mudança. As 66 janelas válidas da .13 também passaram pelo leitor do formato 4. Foram 3.997 envios úteis em 66,704 s, média de **59,92/s**, com 65/66 janelas na faixa, 241 lacunas acima de 25 ms e nenhuma acima de 33,33 ms. Houve 1.198 decisões de extra, com 1.193 envios, três descartes por histórico, dois intencionais e zero repetições. Dos 1.193, o motor gravou 438 limites de dois passos, 498 de três e 257 de quatro. O FSR real do Gamescope e a APU do Deck ficam fora deste ensaio.

### Movimento e contornos

[Comparação com referência analítica](validacao/quality-60-v13.csv) a 640×360 com `bench/reference.py`, cena instrumentada apenas para o teste, relógio de teste em 8× e pares de entrada iguais nas duas versões. Em 21 pares o traço fixo teve erro zero. No corte de referência o erro foi zero. Nos 20 pares móveis o pior erro absoluto médio por par aumentou de 2,5701 para 2,6098 no contorno, de 6,2348 para 6,3523 no fundo revelado e de 1,0556 para 1,0750 nos fios. Contorno e fundo ficaram dentro da tolerância de 5%. A verificação de inversão passou nas duas versões. A cena é pequena e não representa todas as câmeras, partículas e interfaces dos jogos.

### Entrada fixa a 30 FPS

Na [passagem isolada da .13](validacao/fixo-30-v13.csv), com `--fps 30 --size 480x270 --segundos 55`, as 51 janelas após as duas iniciais ficaram entre 59 e 61 envios úteis/s. Foram 1.557 reais e 1.557 previsões em 51,889 s somados pelas janelas, cerca de 60,01 envios/s com arredondamento. Nenhum intervalo acima de 25 ms. O maior mediu 17,433 ms. A meta de 98% foi atendida nesta cena com margem. Não houve teste equivalente no Trails ou em 1152×720 com FSR no aparelho.

### Camada de depuração

Nos [nove cenários Linux](validacao/linux-60-v13.csv), 3.122 reais em ordem e 1.828 pares de previsão, sem envio da previsão antes do real, divergência no prazo calculado ou erro de validação. O relógio simulado foi ajustado para 2×. As colunas de cadência descrevem a última janela de cada cenário. Os intervalos do traço excluem os primeiros 90. A execução com variação terminou em 40,9 → 59,9 na última janela, com cobertura completa no monitor simulado. As unidades C++ também passaram. Com sincronização e Khronos Validation 1.4.372 em lavapipe, passaram os casos de pico a 30 FPS com identificadores de apresentação, recuperação a 44 FPS, aquisição, HUD e superfície de 10 bits. A versão 1.4.309 do validador havia parado na espera final por um identificador de apresentação depois de 210 reais. A repetição com o validador atualizado concluiu os 210 reais sem esse bloqueio. Não foi determinada a causa da diferença entre validadores.

## Atualização, reversão e o que falta testar

O painel passou na verificação TypeScript e nos 21 testes Node. A instalação com o backend do Decky simulado em Linux como usuário comum preservou dois perfis, as opções de DXVK e VKD3D e o upscale ao atualizar, voltar à .12 e reinstalar a .13. A coleta continuou desligada. O teste de rede local verificou a negociação entre as quatro versões do protocolo e a confirmação de recebimento. No teste de menu com o sinal de foco simulado, a camada passou de 60 envios para 30 reais sem previsões e voltou à geração depois de expirar o sinal. O teste do atualizador valida o pedido de confirmação. A instalação real pelo Decky precisa ser confirmada no aparelho.

No Deck a 60 Hz, comece pelo mesmo percurso no Trails em 1152×720 com FSR confirmado. Compare nativo e duas passagens por versão na ordem .12, .13, .13, .12. Mantenha a potência e a fila iguais, aqueça 30 s e meça 120 s por passagem. Repita em 1280×800. Só experimente 1024×640 se o jogo aceitar e você quiser testar a redução com reinício. Separe os trechos abaixo de 30, as mudanças de área, as travadas e o retorno do menu.

Ainda faltam testes em aparelho com três caminhos gráficos, DXVK, VKD3D-Proton e Vulkan nativo, além de energia, temperatura e pior minuto de uma partida de 15 minutos. Para o limite de 80 ms, filme botão e tela juntos a 240 quadros/s ou mais e compare a mediana e o p95 de pelo menos 50 ações por condição. As medições internas não incluem a leitura do botão, toda a simulação do jogo e a resposta do painel.
