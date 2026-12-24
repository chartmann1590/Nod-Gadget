title: Give your Nod server an address with Tailscale Funnel or Cloudflare
description: Make a self-hosted Nod reachable for your gadget from anywhere, without opening ports. Step by step with Tailscale Funnel or Cloudflare Tunnel, both free.
name: Give Nod an address
heading: Give Nod an address
lead: The gadget needs a web address that leads to your Nod, so that it also works away from home.
picture: address
alt: The gadget reaches Nod through an encrypted address. Only the gadget's part is open, chats and settings stay closed
---
## Which way is yours?

| Your situation | Do this |
|---|---|
| You open Nod at an `https://` address, also away from home | Nothing. Use that address and [go on](/tutorials/add-on/). |
| Nod only works at home | [Tailscale Funnel](#the-easiest-way-tailscale-funnel). Free, no domain needed. |
| You own a domain | [Cloudflare Tunnel](#with-your-own-domain-cloudflare-tunnel). Free. |
| The gadget never leaves the house | [Your home network](/guide/#home-network-only) is enough. |

## The easiest way: Tailscale Funnel

1. Install [Tailscale](https://tailscale.com/download) on the computer that runs Nod, and sign in.
2. Open a terminal there and run this. On Linux, put `sudo` in front.

   ```sh
   tailscale funnel --bg --https=8443 --set-path=/api/gadget http://127.0.0.1:4310/api/gadget
   ```

3. The first time, it may show a link to switch on Funnel. Open it, agree, and run the command again.
4. It prints an address such as `https://my-server.tail1234.ts.net:8443/api/gadget`. **Yours is the part before `/api`**: `https://my-server.tail1234.ts.net:8443`. Write it down.

It keeps running after a restart. A new address can take ten minutes to work everywhere.

## With your own domain: Cloudflare Tunnel

1. In the [Cloudflare dashboard](https://one.dash.cloudflare.com/), open **Networks**, then the tunnels page. Create a tunnel of the type **Cloudflared**.
2. Follow what it shows to install the connector on the computer that runs Nod.
3. Add a public hostname with these values:

   | Field | Value |
   |---|---|
   | Subdomain and domain | for example `gadget` and `example.com` |
   | Path | `^/api/gadget/` |
   | Service | `HTTP`, `localhost:4310` |

4. Your address is then `https://gadget.example.com`.

Do not put a Cloudflare Access login or a bot challenge on it. The gadget cannot answer those, and it has its own key.

## Is that safe?

Only the gadget's part of Nod, `/api/gadget/`, can be reached. Your chats, your settings and Nod's website cannot. You open no ports on your router. Every gadget has its own key, and you can cancel it in Nod at any time.

## Did it work?

You will see in the next step. After the add-on is in, open your address with `/api/gadget/poll` behind it. `Device token required` is the right answer.
