title: Add the gadget to your Nod server with one script
description: Install the Nod Gadget add-on on a self-hosted Nod: two commands, what they change, how to check the result and how to undo it.
name: Add the gadget to Nod
heading: Add the gadget to Nod
lead: Two lines on the computer that runs Nod. After that, Nod has a Devices page.
picture: addon
alt: A terminal in which the script ends with the words Done, Nod answers gadgets at your address
---
## Before you start

- Wait until Nod is not working on something. It is away for less than a minute at the end.
- The add-on fits **Nod 0.11.4** and Nod's source of **December 26, 2026**. Update an older Nod first.
- On Windows, use a WSL or Git Bash window for the commands.

## Run the script

1. Get the add-on:

   ```sh
   git clone https://github.com/chartmann1590/Nod-Gadget.git
   ```

2. Run it. Replace `~/nod` with the folder of your Nod source, and the address with [yours](/tutorials/address/):

   ```sh
   sh Nod-Gadget/nod-server/add-gadget.sh ~/nod https://nod.example.com
   ```

3. Wait a few minutes. It is ready when it says **Done. Nod answers gadgets at** your address.

## What it does

- It checks that the add-on fits your version of Nod. If not, it says so and changes nothing.
- It adds the Devices page and the gadget's part of the server.
- It writes your address into Nod's `.env` file and keeps a copy of the old one.
- It restarts Nod and tests the address.

Your chats, memory, keys and other settings stay as they are.

## Check it

Open Nod in your browser. **Devices** is now in the menu.

## If something is not right

| It says | What to do |
|---|---|
| this version of Nod does not match the add-on | [See what your options are.](/guide/#if-the-add-on-does-not-fit) |
| does not reach it yet | Look at [your address](/tutorials/address/) again. A new one can take ten minutes. Then run the script again. |

## Take it out again

```sh
sh Nod-Gadget/nod-server/add-gadget.sh ~/nod --undo
```
