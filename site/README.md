# paper.stephen.im

Paper's website: one static page in `public/`, served by Cloudflare Workers.

```bash
npx wrangler dev      # http://localhost:8787
npx wrangler deploy   # publishes to paper.stephen.im
```

The first deploy needs `npx wrangler login` with the Cloudflare account that holds the `stephen.im` zone. Wrangler then creates the `paper.stephen.im` record and its certificate itself. Pushes to master that change `site/` deploy automatically through `.github/workflows/site.yml` once the repository has the `CLOUDFLARE_API_TOKEN` and `CLOUDFLARE_ACCOUNT_ID` secrets; until then the workflow skips. Make the token from the "Edit Cloudflare Workers" template, with the `stephen.im` zone included.

For a new release, update the version in `public/index.html`: the lead's note, the single-package URL and the source tag.

The fonts are Latin subsets of the ones in `src/fonts`, made with fonttools' `pyftsubset --flavor=woff2`. The demo's publications and text are made up; the screenshot shows real feeds as they publish themselves.
