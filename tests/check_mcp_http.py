"""Optional SDK smoke test. The Qt fixture passes ephemeral credentials via stdin."""

import asyncio
import json
import sys

import httpx
from mcp import ClientSession
from mcp.client.streamable_http import streamable_http_client


async def main():
    config = json.load(sys.stdin)["mcpServers"]["widerpro"]
    async with httpx.AsyncClient(headers=config["headers"], trust_env=False) as client:
        async with streamable_http_client(config["url"], http_client=client) as (rx, tx, _):
            async with ClientSession(rx, tx) as session:
                result = await session.initialize()
                assert result.serverInfo.name == "WiderPro"
                assert len((await session.list_tools()).tools) == 5
                drawn = await session.call_tool("wp_do", {"script": "ly+ Test\nP 0 0 50 80"})
                assert not drawn.isError
                frame = await session.call_tool("wp_get", {"what": "frame"})
                assert "1 strokes" in frame.content[0].text


if __name__ == "__main__":
    asyncio.run(main())
