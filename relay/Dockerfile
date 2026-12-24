FROM node:22-alpine

WORKDIR /app
COPY cloudflare-worker/src ./cloudflare-worker/src
COPY docker-server/package.json ./docker-server/package.json
COPY docker-server/src ./docker-server/src

ENV NODE_ENV=production
ENV PORT=8080
EXPOSE 8080

CMD ["node", "/app/docker-server/src/server.js"]
