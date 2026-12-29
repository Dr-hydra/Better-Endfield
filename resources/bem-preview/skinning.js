// Input and bind matrices stay in the same Unity object space. Only the final
// position/normal is mirrored, so attachment and animation data share one basis.
window.BemSkinning = (() => {
  // Column-major multiplication. Result may alias the right operand.
  function multiply(out, o, left, l, right, r) {
    for (let column = 0; column < 4; column++, o += 4, r += 4) {
      const x = right[r], y = right[r + 1], z = right[r + 2], w = right[r + 3]
      for (let row = 0; row < 4; row++) {
        const i = l + row
        out[o + row] = left[i] * x + left[i + 4] * y + left[i + 8] * z + left[i + 12] * w
      }
    }
  }

  function localMatrix(out, i, pose, p) {
    const x = pose[p], y = pose[p + 1], z = pose[p + 2], w = pose[p + 3]
    const sx = pose[p + 7], sy = pose[p + 8], sz = pose[p + 9]
    const norm = x*x + y*y + z*z + w*w
    const f = norm > 0 ? 2 / norm : 0
    out[i] = (1 - f*(y*y + z*z)) * sx
    out[i + 1] = f*(x*y + z*w) * sx
    out[i + 2] = f*(x*z - y*w) * sx
    out[i + 3] = 0
    out[i + 4] = f*(x*y - z*w) * sy
    out[i + 5] = (1 - f*(x*x + z*z)) * sy
    out[i + 6] = f*(y*z + x*w) * sy
    out[i + 7] = 0
    out[i + 8] = f*(x*z + y*w) * sz
    out[i + 9] = f*(y*z - x*w) * sz
    out[i + 10] = (1 - f*(x*x + y*y)) * sz
    out[i + 11] = 0
    out[i + 12] = pose[p + 4]
    out[i + 13] = pose[p + 5]
    out[i + 14] = pose[p + 6]
    out[i + 15] = 1
  }

  class Palette {
    constructor(gl, program, skeleton, bones, bindposes, joints, weights) {
      this.skeleton = skeleton
      this.bones = bones
      this.bindposes = bindposes
      this.joints = joints
      this.weights = weights
      this.matrices = new Float32Array(16 * bones.length)
      this.gl = gl
      this.texture = gl.createTexture()
      this.jointBuffer = gl.createBuffer()
      this.weightBuffer = gl.createBuffer()
      if (!this.texture || !this.jointBuffer || !this.weightBuffer) {
        this.dispose()
        throw new Error('Cannot allocate skinning buffers')
      }
      // The mesh VAO is current. UInt16 indices are exactly representable as
      // floats and allow unskinned VAOs to retain the default disabled attribute.
      const attribute = (buffer, name, type, data) => {
        const location = gl.getAttribLocation(program, name)
        gl.bindBuffer(gl.ARRAY_BUFFER, buffer)
        gl.bufferData(gl.ARRAY_BUFFER, data, gl.STATIC_DRAW)
        gl.enableVertexAttribArray(location)
        gl.vertexAttribPointer(location, 4, type, false, 0, 0)
      }
      attribute(this.jointBuffer, 'aJoints', gl.UNSIGNED_SHORT, joints)
      attribute(this.weightBuffer, 'aWeights', gl.FLOAT, weights)
      gl.activeTexture(gl.TEXTURE1)
      gl.bindTexture(gl.TEXTURE_2D, this.texture)
      gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA32F, 4, bones.length)
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST)
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST)
      gl.activeTexture(gl.TEXTURE0)
    }

    dispose() {
      this.gl.deleteTexture(this.texture)
      this.gl.deleteBuffer(this.jointBuffer)
      this.gl.deleteBuffer(this.weightBuffer)
    }

    update() {
      const { skeleton, bones, bindposes, matrices } = this
      if (this.version === skeleton.version) return
      for (let i = 0; i < bones.length; i++) {
        multiply(matrices, i * 16, skeleton.world, bones[i] * 16, bindposes[i], 0)
      }
      this.version = skeleton.version
    }

    // The caller selects texture unit 1 before drawing this mesh.
    bind() {
      const gl = this.gl
      gl.bindTexture(gl.TEXTURE_2D, this.texture)
      this.update()
      if (this.uploaded === this.version) return
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 4, this.bones.length, gl.RGBA, gl.FLOAT, this.matrices)
      this.uploaded = this.version
    }

    // CPU skinning only for explicit framing.
    positions(input) {
      this.update()
      const result = new Float32Array(input.length)
      const { joints, weights, matrices: m } = this
      for (let p = 0, k = 0; p < input.length; p += 3, k += 4) {
        const x = input[p], y = input[p + 1], z = input[p + 2]
        let px = 0, py = 0, pz = 0
        for (let j = k; j < k + 4; j++) {
          const weight = weights[j]
          if (!weight) continue
          const i = joints[j] * 16
          px += weight * (m[i] * x + m[i+4] * y + m[i+8] * z + m[i+12])
          py += weight * (m[i+1] * x + m[i+5] * y + m[i+9] * z + m[i+13])
          pz += weight * (m[i+2] * x + m[i+6] * y + m[i+10] * z + m[i+14])
        }
        result[p] = px
        result[p + 1] = py
        result[p + 2] = pz
      }
      return result
    }
  }

  return class Skeleton {
    constructor(nodes, mirrorX) {
      this.mirrorX = mirrorX
      this.parents = new Int32Array(nodes.length)
      this.rest = new Float32Array(nodes.length * 10)
      this.pose = new Float32Array(this.rest.length)
      this.world = new Float32Array(nodes.length * 16)
      this.version = 0
      nodes.forEach(({ parent, rest }, i) => {
        if (!Number.isInteger(parent) || parent < -1 || parent >= i || rest?.length !== 10) {
          throw new Error('Invalid skeleton at node ' + i)
        }
        this.parents[i] = parent
        this.rest.set(rest, i * 10)
      })
      this.setPose(null)
    }

    setPose(values) {
      const pose = values ?? this.rest
      if (pose.length !== this.rest.length) throw new Error('Pose size differs from skeleton')
      let changed = this.version === 0
      for (let i = 0; i < pose.length; i++) {
        if (!Number.isFinite(pose[i])) throw new Error('Non-finite joint pose')
        if (this.pose[i] !== pose[i]) changed = true
      }
      if (!changed) return
      this.pose.set(pose)
      for (let i = 0; i < this.parents.length; i++) {
        const offset = i * 16, parent = this.parents[i]
        localMatrix(this.world, offset, this.pose, i * 10)
        if (parent !== -1) multiply(this.world, offset, this.world, parent * 16, this.world, offset)
      }
      this.version++
    }

    async prepare(gl, skin, count, fetchBlob) {
      const { bones, bindposes, jointsBlob, weightsBlob } = skin
      if (!bones?.length || bones.length > gl.getParameter(gl.MAX_TEXTURE_SIZE) || bindposes?.length !== bones.length
          || bones.some(i => !Number.isInteger(i) || i < 0 || i >= this.parents.length)
          || bindposes.some(m => m?.length !== 16 || !m.every(Number.isFinite))) {
        throw new Error('Invalid skin palette')
      }
      const [j, w] = await Promise.all([fetchBlob(jointsBlob), fetchBlob(weightsBlob)])
      if (j.byteLength !== count * 8 || w.byteLength !== count * 16) throw new Error('Invalid skin stream size')
      const joints = new Uint16Array(j.buffer, j.byteOffset, count * 4).slice()
      const weights = new Float32Array(w.buffer, w.byteOffset, count * 4).slice()
      for (let i = 0; i < joints.length; i += 4) {
        let sum = 0
        for (let k = i; k < i + 4; k++) {
          // Unused indices can be padding. GLSL fetches all four rows.
          if (!weights[k]) joints[k] = 0
          if (joints[k] >= bones.length || weights[k] < 0) throw new Error('Invalid vertex influence')
          sum += weights[k]
        }
        if (!Number.isFinite(sum) || sum <= 0) throw new Error('Invalid skin weight sum')
        for (let k = i; k < i + 4; k++) weights[k] /= sum
      }
      return program => new Palette(gl, program, this, bones, bindposes, joints, weights)
    }

    positions(mesh) {
      let positions = mesh.skin ? mesh.skin.positions(mesh.live) : mesh.live
      if (this.mirrorX) {
        if (!mesh.skin) positions = positions.slice()
        for (let i = 0; i < positions.length; i += 3) positions[i] *= -1
      }
      return positions
    }
  }
})()
