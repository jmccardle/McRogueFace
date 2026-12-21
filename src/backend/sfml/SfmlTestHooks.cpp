// SfmlTestHooks.cpp -- SFML drawing render_context_probe's cases directly (#755 S11):
// testhooks/BackendReference.h. Compiled only into a test-hooks build (CMakeLists.txt filters
// it out of every other build, as src/testhooks/).
//
// The blend modes are spelled out here, independently of SfmlDevice.cpp's (#562/#563), so the
// probe checks the device's definitions rather than repeating them.
#include "testhooks/BackendReference.h"
#include "backend/sfml/Convert.h"

#include <stdexcept>

namespace mcrf::testhooks::reference {

namespace {

void fresh(sf::RenderTexture& rt, mcrf::Vector2u size, mcrf::Color bg)
{
    if (!rt.create(size.x, size.y)) throw std::runtime_error("no render target");
    rt.clear(toSf(bg));
}

mcrf::Image readBack(sf::RenderTexture& rt)
{
    rt.display();
    const sf::Image img = rt.getTexture().copyToImage();
    return mcrf::Image(fromSf(img.getSize()), img.getPixelsPtr());
}

sf::Texture makeTexture(const std::uint8_t* rgba, mcrf::Vector2u size)
{
    sf::Texture tex;
    if (!tex.create(size.x, size.y)) throw std::runtime_error("no texture");
    tex.update(rgba);
    return tex;
}

sf::BlendMode blendMode(render::Blend blend)
{
    using BM = sf::BlendMode;
    switch (blend) {
        case render::Blend::Alpha:         return sf::BlendAlpha;
        case render::Blend::Add:           return sf::BlendAdd;
        case render::Blend::CachePaint:
            return BM(BM::SrcAlpha, BM::OneMinusSrcAlpha, BM::Add, BM::One, BM::OneMinusSrcAlpha, BM::Add);
        case render::Blend::Premultiplied: return BM(BM::One, BM::OneMinusSrcAlpha, BM::Add);
    }
    throw std::logic_error("reference::blendMode: unknown blend state");
}

const sf::Vertex* asSf(const render::Vertex* v)
{
    static_assert(sizeof(render::Vertex) == sizeof(sf::Vertex), "render::Vertex must match sf::Vertex");
    return reinterpret_cast<const sf::Vertex*>(v);
}

} // namespace

mcrf::Image triangles(mcrf::Vector2u size, mcrf::Color bg, const render::Vertex* vertices,
                      std::size_t count, const render::Affine2D& xf)
{
    sf::RenderTexture rt;
    fresh(rt, size, bg);
    const sf::Transform sx(xf.a, xf.b, xf.tx, xf.c, xf.d, xf.ty, 0.f, 0.f, 1.f);
    rt.draw(asSf(vertices), count, sf::Triangles, sf::RenderStates(sx));
    return readBack(rt);
}

mcrf::Image texturedList(mcrf::Vector2u size, mcrf::Color bg, const render::Vertex* vertices,
                         std::size_t count, render::Blend blend, const std::uint8_t* rgba,
                         mcrf::Vector2u tex_size)
{
    const sf::Texture tex = makeTexture(rgba, tex_size);
    sf::RenderTexture rt;
    fresh(rt, size, bg);
    sf::RenderStates st(blendMode(blend));
    st.texture = &tex;
    rt.draw(asSf(vertices), count, sf::Triangles, st);
    return readBack(rt);
}

mcrf::Image sprite(mcrf::Vector2u size, mcrf::Color bg, const std::uint8_t* rgba,
                   mcrf::Vector2u tex_size, mcrf::IntRect src, mcrf::Vector2f pos,
                   mcrf::Vector2f scale, float degrees, mcrf::Color color)
{
    const sf::Texture tex = makeTexture(rgba, tex_size);
    sf::RenderTexture rt;
    fresh(rt, size, bg);
    sf::Sprite s(tex, toSf(src));
    s.setPosition(toSf(pos));
    s.setScale(toSf(scale));
    s.setRotation(degrees);
    s.setColor(toSf(color));
    rt.draw(s);
    return readBack(rt);
}

void make_unreadable(render::RenderDevice&, render::TextureHandle)
{
    throw std::runtime_error("the SFML backend reads a texture's pixels with glGetTexImage "
                             "(sf::Texture::copyToImage), never through its framebuffer: no "
                             "target it can read is unreadable");
}

WindowGoneReport window_gone()
{
    throw std::runtime_error("the SFML backend presents on one window, which owns its own GL "
                             "context: no context outlives it or moves off it");
}

} // namespace mcrf::testhooks::reference
