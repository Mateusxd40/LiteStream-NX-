# LiteStream NX — arquitetura 0.1

## Limites desta versão

O NRO não executa jogos e não fala diretamente com Steam ou Epic. Ele é um cliente Moonlight: descobre/pareia com o Sunshine, recebe vídeo/áudio e envia controles. A conta e a licença permanecem no Windows, onde os launchers oficiais fazem autenticação.

O catálogo exibido no Switch é a lista local exportada pelo Playnite. Isso evita tentar descobrir contas ou licenças pela rede e permite uma biblioteca única para Steam, Epic, GOG, Xbox e executáveis independentes.

## Ciclo de abertura

1. A extensão do Playnite exporta jogos instalados, GUID, nome e capa para `%LOCALAPPDATA%\LiteStreamNX\catalog.json`.
2. `LiteStream.Host sync` faz backup do `apps.json` do Sunshine e cria uma entrada `LSNX | Nome` para cada GUID.
3. O Sunshine inicia a entrada pelo comando do host; o host abre `playnite://playnite/start/<GUID>`.
4. Eventos `OnGameStarting`, `OnGameStarted` e `OnGameStopped` escrevem estado atômico no diretório `state`.
5. O host permanece aguardando. Só libera nova sessão depois de receber `stopped/cancelled`, com timestamp posterior ao lease e PID não vivo.

Steam, Epic e Xbox não precisam ficar abertos permanentemente. O Playnite usa o método de início da integração da loja; o launcher correspondente abre apenas quando o jogo exigir e pode continuar em segundo plano conforme a política da própria loja.

## Falhas consideradas

- Queda de Wi-Fi não significa que o jogo terminou; a sessão fica bloqueada.
- Fechamento do host não libera automaticamente o lease.
- Se o Playnite não emitir um evento confiável, `reset` recusa limpar a sessão.
- O botão 'solicitar saída' envia Alt+F4; não mata processo nem garante que o jogo aceite fechar.
- A entrada forçada original do Sunshine continua disponível, mas exige confirmação e pode perder dados não salvos.

## Próxima camada

Depois do primeiro teste em hardware, podemos adicionar:

- leitura de métricas do Moonlight no overlay;
- perfis por jogo (720p/60, 1080p/30, bitrate);
- thumbnail/cache e busca local;
- modo mouse aprimorado para TFT;
- sincronização acionada pelo menu, com endpoint local autenticado ou geração segura de `apps.json`.
