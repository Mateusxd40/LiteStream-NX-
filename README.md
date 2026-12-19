# LiteStream NX

Cliente de streaming local para Nintendo Switch Lite (Mariko), com catálogo nativo em PT-BR e host Windows. **Versão 0.1 experimental — código inicial, sem validação em hardware.**

O projeto está em `Mateusxd40/LiteStream-NX-`. A primeira compilação do host Windows passou no CI; o NRO depende do job nativo e ainda precisa ser testado no Lite.

## Arquitetura

- Cliente NRO: overlay reproduzível sobre Moonlight-Switch v1.5.0, compilado a partir do commit fixo indicado em `scripts/build_switch.sh`. Protocolo, pareamento, controles, áudio e decoder permanecem upstream.
- Windows: Sunshine faz captura/encoding NVENC e o Playnite fornece biblioteca multiloja. LiteStream.Host (.NET 8) mantém uma sessão ativa por vez, chama o Playnite e acompanha os eventos de início/encerramento. Ninguém precisa fornecer senha de loja ao NRO.
- Catálogo: extensão Playnite exporta apenas jogos instalados e não ocultos, com capas locais. O host sincroniza esses itens com Sunshine, preservando entradas não gerenciadas. O cliente filtra o catálogo pelo prefixo interno LSNX.
- Perfil inicial 720p/60, H.264, 15 Mbps; aceleração por hardware habilitada, sem alteração de clock.

## Instalar e testar (experimental)

1. No Windows, instalar Sunshine e Playnite; configurar as integrações Steam/Epic/Xbox e autenticar as respectivas contas. Importar biblioteca e baixar metadados no Playnite.
2. Copiar a pasta `playnite` para `%APPDATA%\Playnite\Extensions\LiteStreamNX_Catalog` (em instalação portátil, usar a pasta Extensions correspondente). Reiniciar Playnite e atualizar a biblioteca. Confirmar o arquivo `%LOCALAPPDATA%\LiteStreamNX\catalog.json`.
3. Publicar/baixar o host pelo CI. Extrair o executável para uma pasta permanente (não temporária). Com **Sunshine parado**, inclusive seu serviço caso configurado, executar em PowerShell:
   ```powershell
   .\LiteStream.Host.exe sync "C:\Program Files\Sunshine\config\apps.json"
   ```
   Ajustar o caminho se necessário. O host faz backup do arquivo antes de gravar. Iniciar Sunshine novamente. Nova sincronização após instalar/remover jogos.
4. Compilar o NRO pelo workflow experimental (ou `bash scripts/build_switch.sh` em ambiente devkitPro com dependências upstream). Copiar o NRO para `/switch/LiteStream-NX/LiteStream-NX.nro` por FTP. Abrir homebrew via title override (segurar R ao abrir um jogo).
5. Na mesma rede, adicionar IP do PC e fazer pareamento PIN no Sunshine. Abrir a biblioteca; selecionar um jogo. Use o menu do próprio jogo para salvar e sair.

## Segurança e ciclo de sessão

- Não expõe uma API de execução de comandos pela rede. Apenas o Sunshine pareado recebe comandos de streaming; o wrapper recebe GUIDs existentes no catálogo local.
- Sessão exclusiva via file lock e registro persistente; falha de Wi-Fi não é um pedido de quit. Se o wrapper morrer, a sessão anterior precisa ser confirmada como encerrada.
- O menu oferece desconectar sem fechar e solicitar Alt+F4 com confirmação. Alt+F4 atua na janela em foco, pode abrir um diálogo de salvamento e não garante que o jogo aceite sair. Prefira a saída nativa do jogo.
- A opção de encerramento forçado do Sunshine continua disponível no catálogo com aviso; não a use durante salvamento.
- Se o Playnite não conseguir confirmar o processo/cancelamento, o host bloqueia novas sessões. `reset` apenas limpa uma sessão já comprovadamente encerrada. Jogos abertos fora do Playnite e launchers com tracking incorreto exigem validação manual.
- Utilize somente a LAN; não encaminhe portas do Sunshine para a internet.

## Decisões de segurança

O host não aceita caminho de executável, argumento ou comando arbitrário vindo do Switch. Ele aceita apenas um GUID presente no catálogo exportado pelo Playnite e monta o URI oficial do Playnite. A sincronização é local, exige Sunshine parado e cria backup antes de substituir `apps.json`.

## Próximas etapas

Testar no Switch Lite e RTX 3050 (controle integrado, TFT touch, God of War, Steam/Epic), avaliar fim de sessão real e quedas de rede, validar consumo/latência e depois evoluir sincronização online e perfis por jogo. Não há garantia de latência < 50ms ou 60 FPS antes de medir.

## Créditos e licença

Base GPL-3.0: [Moonlight-Switch](https://github.com/XITRIX/Moonlight-Switch), [Moonlight Common C](https://github.com/moonlight-stream/moonlight-common-c) e dependências upstream. Host e alterações disponibilizados sob GPL-3.0; manter créditos e distribuir a fonte correspondente e a receita de build junto a qualquer binário. Sunshine e Playnite permanecem componentes externos. Este projeto não é afiliado à Nintendo, Microsoft ou Moonlight.

### Recuperação manual de sessão sem confirmação

Se o Playnite travou e não emitiu evento de encerramento: verifique no Gerenciador de Tarefas que **nenhum jogo** continua aberto, pare Sunshine/Playnite e faça backup de `%LOCALAPPDATA%\LiteStreamNX\active.json` e da pasta `state`, renomeando-os antes de reiniciar. Nunca faça isso durante uma partida ou sincronização. Esta recuperação é manual na versão 0.1.

### Verificação

O script `tests/check_overlay.py` verifica a aplicação das mudanças no checkout fixado; não substitui compilação nem teste de streaming. O host possui `self-test` para fusão do catálogo e estados de sessão, executado pelo CI.
