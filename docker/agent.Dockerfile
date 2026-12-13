# Conteneur isolé pour la boucle autonome de Claude Code.
# Il contient la chaîne PC (SDL2/OpenGL, Xvfb pour le smoke-test) ; les builds Dreamcast et PS2
# avec les vraies toolchains tournent dans la CI GitHub (.github/workflows/ci.yml).
#
# Build : docker build -f docker/agent.Dockerfile -t dreamcastagne-agent .
FROM ubuntu:24.04

ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential cmake pkg-config git ca-certificates curl jq \
      libsdl2-dev libgl-dev libgl1-mesa-dri xvfb xauth \
      nodejs npm gh \
    && rm -rf /var/lib/apt/lists/*

RUN npm install -g @anthropic-ai/claude-code

# Utilisateur sans privilèges : pas de sudo, pas d'accès au socket Docker de l'hôte.
RUN useradd -m -s /bin/bash agent
USER agent
WORKDIR /work

# Identité git de l'agent (les commits seront signés de ce nom)
RUN git config --global user.name "Claude (agent DreamCastagne)" \
 && git config --global user.email "claude-agent@users.noreply.github.com" \
 && git config --global pull.ff only

ENV LIBGL_ALWAYS_SOFTWARE=1 \
    SDL_AUDIODRIVER=dummy

# Au démarrage : authentifie git via gh (GH_TOKEN), puis lance la boucle.
CMD ["bash", "-lc", "gh auth setup-git && exec ./scripts/agent-loop.sh"]
