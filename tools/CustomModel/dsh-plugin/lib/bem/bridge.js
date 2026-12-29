// Creator preview is read-only. Draft changes live only in this page.
window.BemHost = {
  async request(message) {
    const request = JSON.parse(message)
    if (request.type !== 'load') return
    const en = document.documentElement.lang === 'en'
    document.getElementById('reload').textContent = en ? 'Restore defaults' : '恢复默认'
    try {
      const response = await fetch('./load', {
        method:'POST', headers:{'Content-Type':'application/json'}, body:message,
      })
      if (!response.ok) throw Error('HTTP ' + response.status)
      await window.bemPreviewLoad(await response.text())
    } catch (error) {
      window.bemPreviewError((en ? 'Check the preview host log. ' : '请查看预览宿主日志。') + error.message)
    }
  },
}
