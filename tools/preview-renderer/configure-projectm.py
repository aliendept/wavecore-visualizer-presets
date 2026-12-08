"""Adapt the pinned projectM desktop build for offscreen, fixed-step capture."""
from pathlib import Path
import sys

source = Path(sys.argv[1]) / "src/libprojectM"


def replace(filename, before, after):
    path = source / filename
    original = path.read_text()
    if after in original:
        return
    if original.count(before) != 1:
        raise RuntimeError(f"Unexpected projectM source in {path}")
    path.write_text(original.replace(before, after, 1))


replace(
    "TimeKeeper.cpp",
    "    auto currentTime = std::chrono::high_resolution_clock::now();\n\n"
    "    double currentFrameTime = std::chrono::duration<double>(currentTime - m_startTime).count();",
    "    const double currentFrameTime = m_currentTime + 1.0 / 60.0;",
)
replace(
    "ProjectM.cpp",
    "    // Update FPS and other timer values.",
    "    GLint outputFramebuffer = 0;\n"
    "    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &outputFramebuffer);\n\n"
    "    // Update FPS and other timer values.",
)
replace(
    "ProjectM.cpp",
    "    // ToDo: Allow external apps to provide a custom target framebuffer.\n"
    "    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);",
    "    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(outputFramebuffer));",
)


# Replace the complete streaming store so the driver can keep queued draws on
# the old store while it uploads vertices for the next custom shape.
for buffer_name in ("m_vboIdTextured", "m_vboIdUntextured"):
    binding = f"glBindBuffer(GL_ARRAY_BUFFER, {buffer_name});\n\n            "
    replace(
        "MilkdropPreset/CustomShape.cpp",
        binding + "glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(TexturedPoint) * (sides + 2), vertexData.data());",
        binding + "glBufferData(GL_ARRAY_BUFFER, sizeof(TexturedPoint) * (sides + 2), vertexData.data(), GL_STREAM_DRAW);",
    )

replace(
    "MilkdropPreset/CustomShape.cpp",
    "glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizei>(sizeof(Point) * sides), points.data());",
    "glBufferData(GL_ARRAY_BUFFER, sizeof(Point) * sides, points.data(), GL_STREAM_DRAW);",
)
