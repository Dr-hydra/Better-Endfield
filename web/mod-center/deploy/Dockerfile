FROM node:24-alpine
WORKDIR /app
COPY package.json package-lock.json ./
RUN npm ci --omit=dev --no-audit --no-fund && npm cache clean --force
COPY mod-center/server/ server/
COPY mod-center/shared/ shared/
COPY mod-center/dist/ dist/
ENV NODE_ENV=production HOST=0.0.0.0 PORT=9017 DATABASE_PATH=/data/catalog.sqlite UPLOAD_DIRECTORY=/data/uploads
USER 10001:10001
CMD ["node", "server/server.mjs"]
