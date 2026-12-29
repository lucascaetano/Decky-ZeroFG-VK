# ZeroFG para Steam Deck · 60 FPS dinâmicos

Esta versão independente do [Decky-ZeroFG-VK](https://github.com/sherkovpt/Decky-ZeroFG-VK/tree/869cdd18333cf9c3f59c25482f323eb2adcb665b)
usa o [ZeroFG 1.3.0](https://github.com/ZeroFGLabs/ZeroFG/tree/1e4b887c535d68d94051a9603026d04f60994e0b)
para jogos Vulkan de 64 bits no Steam Deck LCD e OLED. Inclui jogos de Windows que usam DXVK ou VKD3D-Proton.
O único binário de geração no pacote é a camada Linux x86-64. O perfil é experimental e requer validação no aparelho.

**A meta é preservar a maior taxa possível de quadros reais e completar as lacunas até 60 FPS.**
Os quadros gerados não acrescentam novas amostras dos controles. A interpolação precisa de duas imagens consecutivas.
Ela pode melhorar a fluidez visual e ainda acrescentar atraso. Para jogos competitivos, prefira a taxa nativa.

## Instalação

1. Feche o jogo. Transfira `Decky-ZeroFG-VK-v0.5.0-deck.1.zip` para o Steam Deck sem descompactar.
2. No Decky Loader, ative o modo de desenvolvedor. Em **Developer → Install Plugin from ZIP File**, escolha o ZIP.
3. Abra **ZeroFG · Deck** no menu de acesso rápido. Ative **Gerar quadros** (*Generate frames*) e **60 FPS dinâmicos** (*Dynamic 60 fps*).
4. Em **Escolher jogos** (*Choose games*), conecte um jogo local sem anti-cheat. O plugin adiciona o inicializador nas opções do jogo. Abra o jogo novamente.
5. Para acompanhar o resultado, selecione **Mostrar FPS no jogo → Detalhes**. O painel está disponível em português e inglês conforme o idioma do navegador do Decky.

O ZIP do plugin usa o mesmo identificador, perfil e inicializador da versão original. Ele substitui a instalação anterior.
Guarde uma cópia dos ajustes antes de trocar de versão. O perfil novo fica selecionado por padrão, mas a geração começa desligada.
Perfis manuais antigos e os que já economizavam bateria preservam essa escolha. O atualizador do projeto original fica inativo nesta versão.

### Teste opcional antes de instalar

Se tiver o arquivo separado `DeckFG-Teste-v0.5.0-deck.1.zip`, extraia-o no modo Desktop. Abra um terminal dentro de `DeckFG-Teste` e execute `python3 medir.py` com a tela em 60 Hz.
O teste usa a mesma biblioteca do plugin apenas em uma cena sintética de 1280×800. Leva cerca de 45 segundos e grava um relatório local. Veja `LEIA-ME.md` na pasta de teste para outras taxas e resoluções.
Use somente o ZIP que começa com `Decky-ZeroFG-VK-` no instalador do Decky.

## Ajuste recomendado

- **Tela em 60 Hz** nos dois modelos. No OLED a 90 Hz a meta continua em 60, com intervalos desiguais de uma e duas atualizações. Abaixo de 60 Hz a meta acompanha a tela. A opção avançada só informa a frequência à camada.
- Desative o limitador de FPS do Steam e outras formas de geração de quadros, inclusive as internas do jogo. Comece com o limite do jogo desligado. Se ele oscilar muito, compare com um limite estável dentro do próprio jogo.
- Use SDR e deixe algum tempo livre na GPU. Se o jogo não sustenta 30 FPS reais, reduza a resolução ou o nível de detalhe. Evite 3× e 4× se a prioridade for resposta rápida.
- Em **Perfil para este jogo**, cada título pode ter configurações próprias. Desative **60 FPS dinâmicos** para voltar aos modos automático, economia ou manual do projeto original. A troca de perfil é possível durante a partida. Reinicie para redimensionar a cadeia de imagens ao mudar para multiplicadores maiores.

### Fila curta no DXVK

Se o jogo usar DXVK, experimente **Avançado → Fila curta no DXVK** no perfil dele. O ajuste começa desligado. Reinicie o jogo sempre que mudar essa opção.
Ele solicita `dxgi.maxFrameLatency = 1` e `d3d9.maxFrameLatency = 1` pelas [opções do DXVK](https://github.com/doitsujin/dxvk/blob/master/dxvk.conf).
O jogo e o driver ainda controlam parte da fila. Compare a mesma cena com a opção ligada e desligada. Se os FPS reais caírem ou surgirem travadas, desligue-a e reinicie.

O inicializador respeita `DXVK_CONFIG`, `DXVK_CONFIG_FILE` e `dxvk.conf` no diretório de inicialização. Se encontrar um deles, mantém a configuração existente.
O ajuste só é solicitado ao iniciar com a geração e o perfil dinâmico habilitados. Não impõe um limite equivalente em Vulkan nativo ou no caminho D3D12 do VKD3D-Proton.

### Taxas esperadas

| FPS reais sustentados | Comportamento esperado com tela a 60 Hz e folga na GPU |
|---|---|
| 60 ou mais | Até 60 reais, sem interpolação |
| 50 | Até 10 gerados por segundo, mantendo os 50 reais |
| 45 | Até 15 gerados por segundo, mantendo os 45 reais |
| 40 | Até 20 gerados por segundo, mantendo os 40 reais |
| 30 | Até um gerado por real, com meta de 60 |
| 24 a 29 | No máximo o dobro da taxa real |
| Abaixo de cerca de 24 | O perfil pausa a interpolação até a taxa se recuperar |

A tabela expressa metas. O custo do jogo e da interpolação, o compositor e o limite de energia afetam o resultado.
Não há garantia de 60 FPS nem de uma latência específica.

## Leitura das métricas

- **40 → 60 FPS** indica quantos quadros chegaram do jogo e quantos foram enviados com sucesso ao driver por segundo. O compositor pode exibir menos.
- **Envio p95** no painel e **P95** no overlay medem, nos quadros reais processados pelo perfil, o tempo entre a entrada na camada em `vkQueuePresentKHR` e a chamada ao driver. Em 95% das amostras do intervalo o tempo ficou até esse valor. Inclui o fim da renderização pendente, a geração e as esperas da camada.
- **Pulados** conta tentativas de preenchimento descartadas. Os intervalos preenchidos intencionalmente só por um quadro real ficam fora dessa contagem.
- **Nativo** indica que só quadros reais estão sendo enviados. O painel distingue a taxa normal, a preparação dos shaders, a taxa de entrada muito baixa e a pausa por sobrecarga da GPU ou da fila de exibição.
- Em **Avançado → Exportar diagnóstico**, o arquivo `~/zerofg-diagnostics.txt` traz `real_fps`, `shown_fps`, `target_fps`, `deck_mode` e `submit_p95_ms`. O campo `hold_p95_ms` isola o tempo entre observar a conclusão da GPU e chamar o driver. O campo `display_p95_ms` mede da entrada na camada até a confirmação de apresentação com `VK_KHR_present_wait` ou `present_wait2`, quando disponível.
- Zero nos tempos pode significar ausência de amostras. Os percentis são calculados por janela de cerca de um segundo. As linhas `deck` do registro consolidam dez janelas e mostram o maior p95 de cada métrica. O campo legado `latency_ms` é uma previsão do agendador. O diagnóstico contém nomes de jogos, perfis e informações do aparelho. Revise-o antes de compartilhar.

Esses tempos não incluem a leitura do controle nem medem a luz do painel. Para medir o atraso de ponta a ponta, filme o botão e a tela juntos em alta velocidade.
Compare o mesmo trecho do jogo, com os mesmos gráficos, frequência, limite de energia e taxa de FPS reais. Repita pelo menos 30 vezes com a geração desligada e ligada.
Conte os quadros entre o acionamento e o primeiro efeito visível. Multiplique por 1000 e divida pelos FPS da câmera para obter milissegundos. Compare a mediana e o p95.

## Compatibilidade e reversão

- Não use em jogos com anti-cheat. A camada é carregada no processo do jogo.
- OpenGL, Vulkan de 32 bits, HDR e aplicativos Flatpak não são suportados. Textos e HUD podem apresentar artefatos.
- Se a imagem falhar, experimente **Modo de compatibilidade**. Se o jogo não iniciar, desconecte-o em **Escolher jogos** ou use temporariamente `DISABLE_ZEROFG_VK=1 %command%` nas opções de inicialização.
- Se usar o plugin Decky Launch Options, prefira a versão 1.19.0 ou mais recente. Em caso de conflito, verifique se a opção original contém uma entrada duplicada `.dlo/run`.
- Para reverter, desative a geração, use **Desconectar todos** e remova o plugin pelo Decky. Se desejar a versão original, instale o [ZIP oficial](https://github.com/sherkovpt/Decky-ZeroFG-VK/releases).
  Ao remover o plugin sem desconectar os jogos, o inicializador permanece na pasta pessoal para que as opções de inicialização continuem válidas.

## Implementação

O controlador em [deck_pacer.h](layer/src/deck_pacer.h) observa os últimos oito intervalos reais. Usa limites diferentes para entrar e sair da interpolação.
Perto da meta o jogo segue diretamente para o driver. Nos demais casos, o relógio de saída reserva uma ou duas posições por par.
O perfil consulta a frequência informada pelo Gamescope e usa 60 se ela for desconhecida. Não introduz atrasos aleatórios para sondar a tela.

O [caminho Vulkan](layer/src/swapchain.cpp) pede duas imagens extras na criação, mantém três imagens de histórico e limita a dois os trabalhos em voo na camada.
Os shaders começam a ser preparados em segundo plano quando o jogo precisa de interpolação. O jogo continua enviando quadros reais durante essa etapa. O driver ainda pode fazer trabalho adicional na primeira execução.
A tentativa de adquirir uma imagem para o quadro gerado usa tempo de espera zero. Se faltar imagem ou houver fila, a prioridade é o quadro real.
O controlador pausa após três interpolações seguidas que gastem pelo menos um período de saída, três entregas consecutivas que ultrapassem dois períodos mais 4 ms, ou seis tentativas de preenchimento sem sucesso.
As novas tentativas aguardam 1, 2, 4 e até 8 segundos. Quando há confirmação de apresentação, três sinais de fila longa permitem descartar um preenchimento para reduzi-la.
O limite de FPS atua depois do envio do quadro do jogo. O aplicativo, o driver e o compositor ainda podem ter suas próprias filas.

## Compilar e testar

Em Linux x86-64 ou WSL com Git, curl, Python 3 e Node 24 ou superior, execute os comandos na raiz. O script baixa versões fixadas do Zig, ZeroFG e dos cabeçalhos Vulkan.

```sh
bash scripts/build-layer.sh
npm ci && npm run check && npm test && npm run build
python3 scripts/package.py
# Opcional, para produzir também o ZIP de teste no aparelho
bash scripts/build-layer.sh --benchmark
python3 scripts/package.py --benchmark build/benchmark/scene
```

O ZIP fica em `out/`. Para os testes de integração use o Vulkan Loader, lavapipe e as camadas de validação Khronos.

```sh
python3 -m unittest discover tests
bash scripts/build-layer.sh --test
python3 layer/tests/run.py build/test --only deck --keep build/deck-traces
python3 layer/tests/run.py build/test --validation /usr/share/vulkan/explicit_layer.d
python3 layer/tests/run.py build/test
python3 tests/e2e.py build/test/test_game
```

Se o manifesto do lavapipe tiver outro nome, passe `--icd /caminho/do/lvp_icd.json` a `run.py`.
Se o driver da CPU for lento, o relógio de teste permite estender cada segundo simulado. Em um servidor X virtual de 24 bits alguns formatos de 10 bits ficam indisponíveis. Repita-os com 30 bits.

```sh
xvfb-run -a python3 layer/tests/run.py build/test --x11 --time-scale 3 --keep build/traces
for caso in x2-10bit deck-10bit
do
  xvfb-run -a -s "-screen 0 1024x768x30 -nolisten tcp" python3 layer/tests/run.py build/test --x11 --time-scale 3 --only "$caso"
done
```

Para checar a sincronização, acrescente `--validation /usr/share/vulkan/explicit_layer.d` às chamadas de `run.py`. Use versões recentes do carregador Vulkan e das camadas de validação com suporte a `present_wait2`.
O teste `tests/e2e.py` usa a biblioteca de lançamento em tempo real. A opção `--overload` testa a recuperação de um driver que demora entre 16,7 e 25 ms para interpolar, mudando a frequência informada de 60 para 40 Hz. Não há escala de tempo no plugin ou no teste portátil.
O teste lógico inclui taxas fracionárias, variações de tempo de quadro, retorno ao modo nativo, sobrecarga, fila e pausas.
O teste Vulkan usa um jogo sintético e uma tela simulada. Seu desempenho em CPU não prevê o desempenho da APU do Steam Deck.

## Créditos e licença

Derivado de [sherkovpt/Decky-ZeroFG-VK](https://github.com/sherkovpt/Decky-ZeroFG-VK) 0.4.1.
Motor [ZeroFG](https://github.com/ZeroFGLabs/ZeroFG) de hy300leosquizz e colaboradores.
O projeto original também credita Decky Loader, ArmadaOS, lsfg-vk e decky-lsfg-vk.
Esta é uma versão independente. [Licença Apache 2.0](LICENSE) e [avisos de terceiros](THIRD_PARTY_NOTICES.md).
