# Teste local do ZeroFG no Steam Deck

Este ZIP opcional abre uma cena Vulkan com um quadrado em movimento. Use o **modo Desktop** do Deck em SDR, de preferência a 60 Hz.
A cena usa a mesma biblioteca Linux do plugin. A camada é carregada somente no processo do teste. Não é preciso instalar o Decky, configurar jogos ou usar `sudo`.

1. Extraia a pasta inteira para uma pasta gravável, por exemplo `Downloads`.
2. Abra a pasta `DeckFG-Teste` no Dolphin. Clique com o botão direito em uma área vazia e escolha **Abrir terminal aqui**.
3. Execute `python3 medir.py`. Deixe a janela visível. O teste abre uma janela por taxa e leva cerca de 45 segundos. Para interromper, use Ctrl+C no terminal.
4. Leia o resumo no terminal. O arquivo `resultado-deck-*.json` fica ao lado do script, com as amostras de cada execução. Para remover o teste, basta apagar a pasta extraída.

O padrão é 1280×800, com 9 segundos a cada taxa de entrada solicitada de 30, 40, 45, 50 e 60 FPS. Para testar o OLED mantido a 90 Hz ou observar uma única taxa por mais tempo, use um dos comandos abaixo.

```sh
python3 medir.py --hz 90
python3 medir.py --fps 30 45 --segundos 20
python3 medir.py --size 1280x720 --fps 40
```

O parâmetro `--hz` informa a frequência da tela à camada. O script não altera a frequência física nem o limite de energia.
A meta é o menor valor entre 60 e a frequência informada. Feche jogos antes do teste e mantenha o mesmo perfil de energia ao comparar resultados.

## Como ler

- **Reais → enviados** são as medianas das taxas que chegaram à camada e saíram para o driver em janelas de aproximadamente um segundo. O compositor pode mostrar menos. O resumo descarta os dois primeiros relatórios de cada taxa quando existem pelo menos quatro.
- **Envio p95 típico** é a mediana dos percentis 95 das janelas que tiveram amostras do interpolador. Mede da entrada da apresentação do quadro real até a chamada ao driver. O JSON traz também o maior p95 observado, o tempo após o sinal da GPU e a conclusão de apresentação quando disponível. Um valor nulo indica ausência de amostra.
- **Modos** contam janelas em interpolação (`fill`), taxa nativa (`native`), preparação (`warming`), recuperação da fila ou da GPU (`busy`) e taxa de entrada muito baixa (`slow`). Em modo nativo é normal não haver medição de envio pelo interpolador.
- **Pulados** soma os preenchimentos descartados nas janelas incluídas. Se houver muitas pausas, repita com resolução menor e verifique o limite de energia.

O teste não simula a carga de um jogo comercial nem mede a latência entre o botão e o painel. O compositor do modo Desktop pode se comportar de forma diferente do modo Jogo.
Para comparar a resposta de um título real, consulte a seção de métricas do README do plugin.
