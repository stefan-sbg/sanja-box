// Bytes that look like an ESP-IDF app image of a project and version, as far
// as the firmware update checks them (same layout as
// test/host/firmware_image.hpp): image magic 0xE9, then the application
// description (magic 0xABCD5432, version, project name) at offset 32.

export function firmwareImage({ project, version, size }) {
  const image = Buffer.alloc(Math.max(size, 256));
  image[0] = 0xe9;
  image.writeUInt32LE(0xabcd5432, 32);
  image.write(version.slice(0, 31), 32 + 16, 'latin1');
  image.write(project.slice(0, 31), 32 + 48, 'latin1');
  for (let i = 256; i < image.length; i++) image[i] = (i * 7) & 0xff;
  return image.subarray(0, size);
}
