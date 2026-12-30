# Testes do ZeroFG para Steam Deck · v0.6.0-deck.5

O **Real primeiro** manteve a prioridade dos quadros do jogo. Na simulação a 60 Hz com FPS variável e confirmações regulares, o tempo médio entre a entrada do quadro real no ZeroFG e sua apresentação simulada caiu de **17,82 para 14,67 ms**. O p95 caiu de **28,99 para 22,65 ms**. Houve 97 atualizações sem imagem nova, contra 359 na .4, uma redução de 73%.

**Ainda falta medir o botão até a tela em um Steam Deck com Trails in the Sky 2nd Chapter.** A simulação começa quando o jogo já chamou `vkQueuePresentKHR`. Ela não observa a leitura do controle, a simulação do jogo, a fila antes da chamada, a varredura da tela ou a resposta dos pixels. Os resultados não garantem menos de 80 ms. Um p95 de 22,65 ms significa que 95% dos quadros reais da amostra levaram até esse tempo no trecho simulado.

## Alterações

- Quando o jogo acelera, o agendador compara os três intervalos mais recentes com a média de oito para reduzir previsões que poderiam ocupar o lugar do próximo quadro real.
- A 60 Hz, quatro intervalos de confirmação regulares permitem alinhar gradualmente a decisão de gerar ao ritmo observado. O ajuste é de até 0,4 ms por quadro. A apresentação do real não espera por essas confirmações. Ao perder a referência, o agendador volta a estimar o ritmo. A 90 Hz ele mantém a meta de 60 FPS sem tentar alinhar dois relógios diferentes.
- Para filtrar pequenas oscilações, o prazo da previsão considera os dois últimos intervalos válidos quando diferem em até 2,5 ms. Se a fila já está atrasada, o agendador pode descartar uma previsão sem tentar compensá-la logo depois.

## Comparação reproduzível do agendador

[Código da simulação](bench/replay.cpp) · [Todas as combinações das duas versões](validacao/replay-v5.csv) · [Testes anteriores da versão .4](https://github.com/lucascaetano/Decky-ZeroFG-VK/blob/v0.6.0-deck.4/VALIDACAO.md)

A tabela usa uma antecedência de 3 ms exigida pelo compositor simulado e uma oscilação de até 1,6 ms nos instantes de chegada. Cada par mostra **.4 → .5**. Os quadros por segundo são envios ao driver simulado. O tempo é o p95 dos quadros reais até a atualização simulada.

| Painel | FPS do jogo | Confirmações | Envios por segundo | p95 em ms | Atualizações sem imagem nova a 60 Hz |
|---|---|---|---|---|---|
| 60 Hz | 30–59 | Sim | 59,37 → 59,83 | 28,99 → 22,65 | 359 → 97 |
| 60 Hz | 30–59 | Não | 59,50 → 59,67 | 32,09 → 30,98 | 282 → 197 |
| 60 Hz | 30 | Sim | 60,00 → 60,00 | 20,23 → 20,23 | 0 → 0 |
| 60 Hz | 40 | Sim | 60,02 → 60,00 | 27,53 → 21,18 | 0 → 0 |
| 60 Hz | 44 | Sim | 59,98 → 60,01 | 26,68 → 21,20 | 8 → 0 |
| 60 Hz | 59 | Sim | 59,95 → 60,00 | 31,26 → 21,12 | 16 → 0 |
| 90 Hz | 30–59 | Sim | 59,96 → 59,98 | 14,04 → 14,03 | Não se aplica |

**Fluidez e limites.** A 30 FPS constantes com oscilação, a raiz do erro quadrático médio (RMS) dos intervalos de envio em relação a 16,67 ms caiu de 0,773 para 0,606 ms. No cenário variável com confirmação a 60 Hz, o p95 dos intervalos entre envios continuou em 26,03 ms. Sem confirmação, o erro RMS subiu de 4,806 para 4,899 ms, mesmo com menos atualizações vazias. A 90 Hz com oscilação, o p95 dos intervalos de envio passou de 25,70 para 26,03 ms. Esses intervalos não medem a qualidade visual das previsões.

Nas 192 combinações, o p95 de apresentação simulado diminuiu em 57, ficou igual em 125 e aumentou em 10, à precisão de 0,001 ms. A maior piora ocorreu a 40 FPS fixos, 60 Hz, com confirmações, sem oscilação e com 6 ms de antecedência exigida. O p95 subiu de 27,63 para 30,75 ms. Nos outros nove casos a piora foi inferior a 0,06 ms. A grade explora casos específicos e não representa uma distribuição de jogos.

### Método e reprodução

Cada combinação usa 16 posições iniciais do relógio do painel e 1.800 quadros de entrada por posição. Descartam-se os primeiros 300, restando 24.000 quadros reais por linha do CSV. A entrada `0` percorre 30, 31, …, 59, 59, …, 30 FPS e repete. As demais entradas são constantes. Em cada versão o teste combina painéis de 60 e 90 Hz, confirmações ligadas ou desligadas, antecedência de 1, 3 ou 6 ms e oscilação de 0 ou 1.600 µs.

O modelo usa uma fila FIFO ideal, 0,3 ms até enviar o quadro real, 2 a 7 ms de trabalho para a previsão e até 0,2 ms para receber a confirmação. A sequência pseudoaleatória é a mesma para ambas as versões. O modelo não simula bloqueios do driver nem uma GPU saturada. `held` conta esperas planejadas para o real e foi zero em todas as linhas. `late_pct` indica a porcentagem de reais que perderam a primeira atualização elegível por causa da fila. `empty_60hz` só é calculado a 60 Hz. Os valores zero nessa coluna a 90 Hz são marcadores.

Na raiz de um checkout da .5 com a tag da .4 disponível, use um compilador C++20. O teste lê apenas o cabeçalho da versão escolhida.

```sh
work=$(mktemp -d)
git show v0.6.0-deck.4:layer/src/deck_pacer.h > "$work/deck_pacer.h"
c++ -std=c++20 -O2 -I"$work" bench/replay.cpp -o "$work/replay4"
c++ -std=c++20 -O2 -Ilayer/src bench/replay.cpp -o "$work/replay5"
"$work/replay4" > "$work/v4.csv"
"$work/replay5" > "$work/v5.csv"
printf '%s\n' "$work"
```

Os dois CSVs foram gerados duas vezes e coincidiram byte a byte. O arquivo consolidado acrescenta a coluna `version`.

## Cena Vulkan a 1280 × 800

Em uma **Radeon RX 7800 XT**, driver 32.0.32031.5009, executei oito rodadas de uma adaptação temporária do teste para Windows. A adaptação usa uma janela Win32 oculta, temporização local e registro dos instantes de apresentação, sem salvar imagens. O código do agendador é o de cada versão. A GPU executou o trabalho gráfico. O teste não usou SteamOS nem mediu a luz da tela.

A cena variou de 30 a 59 FPS e voltou, mudando a taxa a cada quadro, com `--vary --no-catch-up`. Foram 900 quadros reais por rodada. Descartei os primeiros 180 e os últimos 120 na análise. A ordem foi .4, .5, .5, .4 com a camada de tela simulada e depois sem ela. A coluna `trial` identifica o par de rodadas. [Resultados das oito rodadas](validacao/radeon-v5-1280x800.csv).

| Tela simulada de 60 Hz | Envios/s, .4 → .5 | p95 até a apresentação simulada | Atualizações sem imagem nova |
|---|---|---|---|
| Primeiro par | 59,43 → 59,94 | 27,34 → 23,14 ms | 8 → 1 |
| Segundo par | 59,29 → 59,86 | 30,29 → 22,25 ms | 10 → 2 |

Sem a camada de tela simulada, as taxas de envio passaram de 59,36 para 59,54 e de 59,50 para 59,72 FPS. O p95 do intervalo de envio nesse segundo par aumentou de 25,68 para 26,53 ms. Não há medição de apresentação nessas quatro rodadas. O p95 até a chamada ao driver ficou entre 0,059 e 0,067 ms na .5. Esse valor só mede o trecho na CPU antes de chamar o driver.

Cada rodada passou pelo verificador de ordem e prazos da respectiva versão em `layer/tests/run.py`. Não houve erro de apresentação. São poucas rodadas, sujeitas à carga do computador, e os resultados não são uma estimativa da velocidade da APU do Deck.

## Testes no Linux e pacote

- A compilação cruzada usou Zig 0.16.0 para Linux x86-64 com alvo glibc 2.31. A bancada reproduziu a biblioteca da .4 antes de compilar a .5. A biblioteca de produção e a cena de teste são diferentes das compilações de depuração que permitem simular o tempo.
- Passaram os testes unitários em C++, 47 testes Python em Debian 13.8, a verificação de tipos e 14 testes do painel. A comparação contínua do teste em C++ registrou 59,965 envios/s a 60 Hz e 59,967 a 90 Hz, sem pausas nem descartes nesse teste.
- Com lavapipe e uma tela simulada, passaram quatro casos de cadência e sete casos selecionados com validação de sincronização Khronos 1.4.370, incluindo 30, 44 e 59 FPS, mudanças de taxa, troca de modo e recuperação de sobrecarga. O relógio de teste foi dilatado 2× e 3×, respectivamente. O [CSV do Linux](validacao/linux-v5.csv) mostra a janela final de cada caso. O validador 1.4.309 sinalizou `WRITE_AFTER_PRESENT` em dois testes de referência da .4. Ambos passaram ao repetir com 1.4.370. A [nota de compilação](README.md#compilar-e-testar) explica a escolha do validador.
- Os dois ZIPs foram gerados duas vezes, com hashes idênticos em cada repetição. A instalação do plugin em conta sem privilégios, inclusive em caminho com acento, preservação de perfil, mudanças de configuração, opções de DXVK, reinstalação e remoção foram verificadas no Linux.
- Com a biblioteca do ZIP instalado, o teste de 30 FPS alcançou 30 → 60 por sete janelas consecutivas depois de três janelas de aquecimento mais lentas. O teste a 44 FPS passou pela troca de previsão para interpolação e de volta, desligamento e recuperação. O início a frio ainda pode ter engasgos.
- O [teste portátil extraído do ZIP](validacao/portatil-v5.csv) rodou por 36 s com `--variar --size 480x270` em Xvfb e Mesa 25.0.7, sem confirmações da tela. Descartadas as duas primeiras das 35 janelas, a mediana de entrada foi 39,2 FPS e a de saída foi 60,0 FPS, com saída de 59,0 a 60,9. Houve 1.298 reais diretos, 599 previsões, zero pausas e zero descartes nessas 33 janelas. Esse teste de funcionamento em baixa resolução não mede o desempenho a 1280 × 800 no Deck.

## Como verificar no seu Deck

1. [Instale o ZIP](README.md#como-instalar-no-steam-deck), deixe o limitador do Steam desligado e use 60 Hz se disponível. Mantenha **Gerar quadros**, **60 FPS dinâmicos** e **Real primeiro** ligados. Reinicie o jogo.
2. Repita o mesmo percurso no Trails entre uma área leve e outra pesada. Preserve resolução, potência, taxa da tela e ajustes gráficos. Compare a .4 e a .5 em ordem invertida na segunda rodada para reduzir o efeito do aquecimento.
3. Para uma cena sintética opcional, extraia o [ZIP de teste](https://github.com/lucascaetano/Decky-ZeroFG-VK/releases/download/v0.6.0-deck.5/DeckFG-Teste-v0.6.0-deck.5.zip) e rode `python3 medir.py --variar` na pasta extraída. Veja [como ler os dados](bench/LEIA-ME.md). `janelas_com_fase_estavel` indica quando houve confirmações regulares. Zero é normal a 90 Hz ou sem essa informação.
4. Para medir o atraso completo, filme botão e tela juntos a 240 quadros por segundo ou mais, repetindo a mesma ação em várias tentativas. A 240 quadros por segundo, cada quadro do vídeo representa cerca de 4,17 ms. Conte do acionamento visível até a primeira resposta na tela e compare a mediana e o p95. A identificação visual do acionamento é aproximada.
